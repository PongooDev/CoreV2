#include "pch.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/AI/FortAthenaPatrolPath.h"
#include "Athena/FortArenaCamera.h"
#include "Athena/FortControllerComponent_MapDiscoverability.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortInGameMapManager.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoi_DiscoverableComponent.h"
#include "Athena/FortPoiManager.h"
#include "Athena/LivingWorld/FortAthenaLivingWorldManager.h"
#include "Athena/LivingWorld/FortAthenaPatrolPathPointProvider.h"
#include "Building/BGAConsumableSpawner.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingSMActor.h"
#include "Components/BrushComponent.h"
#include "Components/PrimitiveComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FortGameModeZone.h"
#include "FortWorldSettings.h"
#include "Finder.h"
#include "GenericPlatform/GenericPlatformFile.h"
#include "HAL/PlatformFilemanager.h"
#include "HAL/PlatformTime.h"
#include "IPlatformFilePak.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Kismet/KismetTextLibrary.h"
#include "Log.h"
#include "Math/Quat.h"
#include "Misc/CString.h"
#include "Misc/Char.h"
#include "Math/Transform.h"
#include "Misc/CommandLine.h"
#include "Misc/Parse.h"
#include "Natives.h"
#include "Packed.h"
#include "Quests/FortQuestIndicatorData.h"
#include "Quests/FortQuestManager.h"
#include "TimerManager.h"
#include "Templates/Casts.h"
#include "Templates/Function.h"
#include "Templates/Sorting.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UObjectIterator.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cmath>
#include <cstring>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

// What Epic's server has and the client paks don't (3.0 on)
// ----------------------------------------------------------
// Every AFortPoiVolume is a brush volume: its shape is its BrushComponent's BrushBodySetup (convex shapes built from the
// brush when the level was saved), and the BrushComponent is also its root, so the volume's place on the map is that
// component's transform. The client cook strips the BrushComponent of every POI volume (BrushComponent and RootComponent
// are None in 3.0's Athena_LocationVolumes and Athena_GameplayActors), so on a server running from client paks each volume
// has no shape and no place: AFortPoiVolume::PostInitializeComponents (3.0 0x9FDF20) logs "failed to initalized,
// PoiCollisionComp: TestPrimComp0 GetBrushComponent(): None", PoiCollisionComp's PoiBodyInstance is never made, and its
// OverlapComponent (0x9FA6C0, PoiBodyInstance's OverlapTest) never holds. Nothing then gets a location tag: not the Visit
// events of AFortPoiVolume::CheckPawnOverlap, nor the tags Land, Interact and the eliminations ask the game mode for
// (AFortPoiManager::GetTagsForPawnLocation, 0x9EB7C0). What survives the cook is each volume's LocationTags, its
// PoiCollisionComp, and its brush geometry (ABrush::Brush, a UModel in the volume's own space, so it has a size but no
// place).
//
// Epic's code is left as it is. When a volume has its BrushComponent (server assets put back into the build), Epic's
// PostInitializeComponents made its body and Core leaves it alone. Otherwise Core does what PostInitializeComponents
// does with a shape of its own: a UBodySetup with one box, FBodyInstance::InitBody on PoiBodyInstance with no physics
// scene, as Epic's call does.
//
// Where the box goes is worked out from the running world's own data, with no per-build table (Core-Docs
// ServerAssets/Athena-POI-3.0.md). A volume's subject is the last word of its location tag that isn't a number
// (Athena.Location.POI.TiltedTowers -> TiltedTowers, Athena.Location.Meta.GasStation.03 -> GasStation, number 3). Its
// place is the first of these that names the subject:
// 1. Tags: building actors whose StaticGameplayTags end in the subject (Building.Type.Prop.Vehicle.IceCreamTruck for
//    Athena.Location.Quest.Visit.IceCreamTruck.NN).
// 2. Arena cameras: the AFortArenaCamera spectator cameras whose CameraZone is one of the volume's tags, or whose name
//    holds the subject's words (arenaCam_TiltedTowers3). On 3.0 they are in an on-demand sublevel of the persistent map,
//    which Core loads (not into the world) to read them. The place is the plots the middle of the cameras stands in.
// 3. Levels: the plots (ABuildingFoundation streaming boxes) whose streamed level's name holds the subject's first word
//    (Athena_SUB_3x3_GasStation_a for GasStation, Athena_URB_3x3_TacoStand_a for TacoShop, Athena_REM_3x3_Crab_a for
//    Crab). A match that lies inside another match is the same place (a gas station plot inside a gas-station POI plot),
//    and only the innermost one counts.
// Numbered volumes take the n-th match in order of position (X, then Y): nothing in the data says which number is which,
// and the quests only count different ones. A volume with nothing in the data naming it isn't placed, and is logged.
//
// From 9.00 there is a source before all of these, the persistent map's own POI data:
// AFortWorldSettings::BuildingFoundationStreamingData lists every plot with the location tags of the volumes it is in. A
// volume whose tag is there takes the plots carrying it (9.00's Paradise Palms, Frosty Flights, Polar Peak and the others
// no level is named for, beside the 13 with cameras). Season 11 (11.00+, the builds with map discovery:
// UFortControllerComponent_MapDiscoverability) has nothing else for most: 11.00's PowerDam takes six plots by the dam,
// CampCod eight, the BaseCamps three each, BeachBus and MountainVault one, where the names matched
// plots all over the map. The full map ("M") reveals each discovered POI by DiscoverMinimapBitId in
// Apollo_Terrain_Minimap_Discoverabilty (a G8 mask, one value per POI); every tagged plot of the 245 checked lies in its
// POI's region of that mask, so the two agree, and the mask's regions are the reveal areas around the POIs (they tile
// the island), not the volumes. From 11.00 a tag ending in a letter (Athena.Location.UnnamedPOI.Hatch.A) is numbered
// like a numbered one (Hatch, 1).
// Without server-asset volumes every volume gets a place, so two more Season 11 sources follow the plot tags:
// - A volume with no location tags (11.00's FortPoiVolume_POI_CampCod, a second Camp Cod) takes the subject its actor
//   name ends with and the plots tagged with it. So does one whose own tag no plot carries: 11.01 renamed the tag of
//   FortPoiVolume_UnNamed_SnowConeTruck to Athena.Location.UnnamedPOI.SnowCone, but its plot still has 11.00's
//   Athena.Location.UnnamedPOI.SnowConeTruck.
// - A volume no plot is tagged for takes the place the challenge map marks for its tag, from the build's quest
//   indicator data (GatherQuestIndicatorData: ChallengeMapPoiData, matched on 13.00 by the calendar events it holds
//   during, then QuestTagToLocationDataTable). On 12.50 and later, whose plots carry no tags, this places most of them
//   (13.00: 91 of 130, with no server assets for it); the sources below are for the rest.
// - The landmarks no plot is tagged for are found in the running world (FindSeason11Landmark): the full map's discovery
//   mask region of the volume's DiscoverMinimapBitId, or the landmark's own actors on the island's terrain tiles. Each is
//   sized from its own CurrentFortPoiVolumeSize and stands over the landmark as its brush does over its origin.
// - The rest, on a map whose plots carry no tags (12.50, 12.60 and on: BuildingFoundationStreamingData has none), are
//   found by name (ResolveByName), each source kept to the volume's region of the discovery mask when it has one: plots
//   whose level holds the subject's words; plots or actor classes named for the discoverable component's
//   PlayerFacingName (Grumpy Greens for BushFace, The Orchard for AngryApples); actor classes named for the subject
//   (Apollo_Roadsign_Bus_Stop_C for the five BusStop volumes, Agency_Hatch_Base_C for the five Hatch ones); then the
//   subject's first or last word. A numbered set takes a source only when it gives as many places as the set has
//   volumes, so no number is guessed from a list of a different length. A map POI nothing names stands in the middle of
//   its region of the mask. A quest volume nothing names may be a thing in a place another volume has
//   (FindKindInPlace: Athena.Quests.Vault.CattyCorner is inside the actors named *vault* in Catty Corner's box).
// - What the first run (when the world is initialized) can't place is tried again when the match starts: the levels the
//   calendar picks (13.00's water levels) have streamed in by then, with the signs the BusStop and NoFishing sets stand by.
// - From 13.00 (Season 13) every volume has a place. A landmark's or quest's row, and 13.00's challenge map entries, are the
//   volume actor's own location, so the brush stands round it by its own origin, in its own outline (FootprintBoxes) and
//   turned where the data shows it is (TurnOf). Volumes in a plot's own level stand on that plot (FindInOwnLevel). The turns,
//   scales and places nothing in the build gives are 12.61's (Season12Transforms), while the brush is 12.61's too.
// The size is the volume's brush (its UModel bounds, at scale 1: the scale is lost with the component), or what it
// covers when that is larger. From 10.0 the volume has its own size saved (CurrentFortPoiVolumeSize), which gives the
// scale back, and with it the spot where it holds its own plots and no other (FitToPlots).
//
// How close it comes: the server assets paks of 3.0 to 10.40 have the brush components, so the boxes can be laid over
// Epic's. The area a box shares with Epic's over the area of both, the mean of the named places (0 for one not placed):
// 6.21 and 7.10 0.44 and 0.40; 9.00 0.64 (its 21 places as 10.00 has them); 10.x 0.70 for what has tagged plots, worked
// out from 9.00's plots and 10.00's and 10.31's saved sizes. Season 11 has no Epic's to compare with.
namespace
{
    // 15.00 (Chapter 2 Season 5). What the file does from there on only is gated by it, so the earlier builds' volumes, checked
    // against Epic's own, stay where they are.
    constexpr uint32_t Season15Changelist = 14835335;
    // 15.10 (two PC builds, CL-14937640 the first).
    constexpr uint32_t Snowdown2020Changelist = 14937640;
    // Chapter 2 Season 6.
    constexpr uint32_t Season16Changelist = 15685441;

    // A place in the world the data ties to a subject.
    struct FPlace
    {
        FString Name;
        FBox Box;
        // A plot's foundation: where it stands, and whether the world settings give it location tags.
        FVector Origin;
        bool bTagged = false;
        bool bFoundation = false;
        // The way the foundation or actor faces.
        float Yaw = 0.0f;
        // The level an actor is in (its package).
        FName Level;
    };

    enum class EPlaceTrust : uint8_t
    {
        // The build itself says where the volume stands.
        BuildsOwn,
        // 12.61 says so, and the brush still is 12.61's (Season12Transforms).
        Season12,
        // A rule found it by names, actors or the map's picture: worth a look on a new build.
        WorkedOut,
    };

    // How a volume's place was found.
    struct FResolved
    {
        FString Source;
        TArray<FPlace> Places;
        // Arena cameras: the place stands on the lowest of them.
        bool bFromCameras = false;
        // The spread of the arena cameras named for the place, whatever it was found by.
        FBox Cameras;
        // The world settings' plot tags: Epic's own grouping, so plots far apart are still one place (a biome).
        bool bFromMapData = false;
        // The plot tag that gave the place, none where it isn't one tag.
        FName PlotTag;
        // A Season 11 landmark: Places holds the one point it stands on.
        bool bFromLandmark = false;
        // A quest volume for a thing in a placed volume (FindKindInPlace): Places are that thing's actors and plots, and
        // the volume covers them with its own size around each.
        bool bInPlace = false;
        // Places holds one box, the volume's own.
        bool bExact = false;
        // Places holds the one point the volume's own actor stands on (its Origin): the brush lies round it as it was drawn,
        // turned by Yaw, not centred on it.
        bool bPivot = false;
        float Yaw = 0.0f;
        // A volume in a plot's own level: where that level's building actors are, which it has to hold.
        FBox Thing;
        // Its saved size is its brush's as it stands turned (FindTurnedWithLevel), not a scale.
        bool bUnscaled = false;
        // Which kind of source gave it, and how far it can be trusted, for the summary lines.
        const wchar_t* Kind = L"";
        EPlaceTrust Trust = EPlaceTrust::WorkedOut;
    };
}

static bool IsNumber(const FString& Text)
{
    for (int32_t Index = 0; Index < Text.Len(); ++Index)
    {
        if (!FChar::IsDigit(Text[Index]))
        {
            return false;
        }
    }
    return !Text.IsEmpty();
}

// An asset, actor or tag name's words, lower case: "arenaCam_TiltedTowers3" -> arena, cam, tilted, towers, 3;
// "Athena_POI_GenericPlot_GAS_001" -> athena, poi, generic, plot, gas, 001.
static TArray<FString> Words(const FString& Name)
{
    TArray<FString> Result;
    FString Word;
    const auto Flush = [&]()
    {
        if (!Word.IsEmpty())
        {
            Result.Add(Word.ToLower());
            Word.Empty();
        }
    };
    for (int32_t Index = 0; Index < Name.Len(); ++Index)
    {
        const wchar_t C = Name[Index];
        if (!FChar::IsAlnum(C))
        {
            Flush();
            continue;
        }
        if (!Word.IsEmpty())
        {
            const wchar_t Previous = Word[Word.Len() - 1];
            const bool bLowerToUpper = FChar::IsLower(Previous) && FChar::IsUpper(C);
            const bool bDigitChange = FChar::IsDigit(Previous) != FChar::IsDigit(C);
            if (bLowerToUpper || bDigitChange)
            {
                Flush();
            }
        }
        Word += C;
    }
    Flush();
    return Result;
}

// Words are lower case, so FString's case-insensitive == matches as a case-sensitive compare would.
static bool ContainsSequence(const TArray<FString>& Haystack, const TArray<FString>& Needle)
{
    for (int32_t Start = 0; Needle.Num() > 0 && Start + Needle.Num() <= Haystack.Num(); ++Start)
    {
        bool bMatches = true;
        for (int32_t Index = 0; Index < Needle.Num() && bMatches; ++Index)
        {
            bMatches = Haystack[Start + Index] == Needle[Index];
        }
        if (bMatches)
        {
            return true;
        }
    }
    return false;
}
namespace
{

    // What a volume's location tags say it is: the last word of a tag that isn't a number, and that number, if any
    // (Athena.Location.Meta.GasStation.03 -> GasStation, 3).
    struct FSubject
    {
        FString Name;
        int32_t Number = 0;
        // A numbered subject's set: its tag without the number (Athena.Quests.Location.BusStop for ...BusStop.03). Empty for
        // a subject that isn't in one.
        FString Family;
    };
}

static TArray<FString> TagSegments(const FString& TagName)
{
    TArray<FString> Segments;
    for (int32_t Start = 0; Start < TagName.Len();)
    {
        const int32_t Found = TagName.Find(L".", ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
        const int32_t Dot = Found < 0 ? TagName.Len() : Found;
        Segments.Add(TagName.Mid(Start, Dot - Start));
        Start = Dot + 1;
    }
    return Segments;
}

// The place a Season 11 volume's actor is named for: FortPoiVolume_POI_CampCod -> CampCod.
static FString NamedPlaceOf(const AFortPoiVolume* Volume)
{
    const FString ActorName = Volume->GetName();
    int32_t Underscore = -1;
    return ActorName.FindLastChar(L'_', Underscore) ? ActorName.Mid(Underscore + 1) : FString();
}

static FSubject SubjectOf(const AFortPoiVolume* Volume, bool bMapPoiData)
{
    for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
    {
        TArray<FString> Segments;
        const FString TagName = Tag.TagName.ToString();
        for (int32_t Start = 0; Start <= TagName.Len();)
        {
            const int32_t Found = TagName.Find(L".", ESearchCase::CaseSensitive, ESearchDir::FromStart, Start);
            const int32_t Dot = Found < 0 ? TagName.Len() : Found;
            Segments.Add(TagName.Mid(Start, Dot - Start));
            Start = Dot + 1;
        }
        FSubject Subject;
        bool bNumbered = false;
        if (Segments.Num() > 0 && IsNumber(Segments[Segments.Num() - 1]))
        {
            Subject.Number = FCString::Atoi(*Segments[Segments.Num() - 1]);
            Segments.RemoveAt(Segments.Num() - 1);
            bNumbered = true;
        }
        else if (bMapPoiData && Segments.Num() > 1 && Segments[Segments.Num() - 1].Len() == 1 && FChar::IsAlpha(Segments[Segments.Num() - 1][0]))
        {
            Subject.Number = static_cast<int32_t>(FChar::ToUpper(Segments[Segments.Num() - 1][0]) - L'A') + 1;
            Segments.RemoveAt(Segments.Num() - 1);
            bNumbered = true;
        }
        if (Segments.Num() > 0 && !Segments[Segments.Num() - 1].IsEmpty())
        {
            Subject.Name = Segments[Segments.Num() - 1];
            int32_t Dot = -1;
            // From Season 11 a set can start at 0 (13.00's Athena.Quests.Location.NoFishing.00 to .05, six volumes by six
            // No Fishing signs): its 0 is one of the set. Before, a 0 isn't a number of a set.
            const bool bInSet = Subject.Number > 0 || (bMapPoiData && bNumbered);
            Subject.Family = bInSet && TagName.FindLastChar(L'.', Dot) ? TagName.Left(Dot) : FString();
            return Subject;
        }
    }
    // Season 11: a volume without tags is named for its place (FortPoiVolume_POI_CampCod).
    if (bMapPoiData && Volume->LocationTags.Num() == 0)
    {
        return { NamedPlaceOf(Volume) };
    }
    return {};
}

// An offset turned by a yaw, in degrees.
static FVector TurnedBy(const FVector& Offset, float Yaw)
{
    const float Radians = Yaw * 3.14159265f / 180.0f;
    const float Cos = std::cos(Radians);
    const float Sin = std::sin(Radians);
    return FVector(Offset.X * Cos - Offset.Y * Sin, Offset.X * Sin + Offset.Y * Cos, Offset.Z);
}

static FBox ActorBox(AActor* Actor)
{
    FVector Origin;
    FVector Extent;
    Actor->GetActorBounds(false, Origin, Extent);
    return FBox(Origin - Extent, Origin + Extent);
}

// The asset a streamed level instance was made from: "/Temp/Game/Athena/Maps/POI/Athena_POI_City_001_43" ->
// "Athena_POI_City_001".
static FString LevelAssetName(const FString& LevelPackage)
{
    int32_t Slash = -1;
    LevelPackage.FindLastChar(L'/', Slash);
    FString Name = LevelPackage.Mid(Slash + 1);
    int32_t Suffix = -1;
    if (Name.FindLastChar(L'_', Suffix) && IsNumber(Name.Mid(Suffix + 1)))
    {
        Name = Name.Left(Suffix);
    }
    return Name;
}

// A foundation's plot: its streaming box (the plot's tile, in the foundation's space) moved onto the map.
static FBox PlotBox(ABuildingFoundation* Foundation, const FTransform& Transform)
{
    const FBox Local = Foundation->StreamingBoundingBox;
    if (!Local.IsValid || Local.Max.X <= Local.Min.X || Local.Max.Y <= Local.Min.Y)
    {
        return ActorBox(Foundation);
    }
    FBox World;
    for (int32_t Corner = 0; Corner < 8; ++Corner)
    {
        const FVector Point((Corner & 1) ? Local.Max.X : Local.Min.X, (Corner & 2) ? Local.Max.Y : Local.Min.Y, (Corner & 4) ? Local.Max.Z : Local.Min.Z);
        World += Transform.TransformPosition(Point);
    }
    return World;
}
namespace
{

    struct FCamera
    {
        FString Name;
        FVector Location;
        FName Zone;
    };

    // Season 11: an actor of the island's terrain, the persistent map's tile levels (Apollo_Terrain_Sub_A1 to _H8, which
    // its grid foundations stream), with its class's name and its tile (H7).
    struct FTerrainActor
    {
        AActor* Actor = nullptr;
        FString ClassName;
        FString Tile;
        FVector Location;
    };

    // Season 11: the full map's discovery mask (one byte a pixel; a POI's pixels hold its DiscoverMinimapBitId) and how
    // the map lays the world on it.
    struct FDiscoveryMask
    {
        const uint8_t* Pixels = nullptr;
        // The pixels read back from the texture's package when the texture holds none (ReadInlineTopMip).
        TArray<uint8_t> PackageBytes;
        int32_t SizeX = 0;
        int32_t SizeY = 0;
        // The world width the map covers: MapWorldScale * MapLayerSize (AFortInGameMapManager).
        float MapWidth = 0.0f;
        bool bFlipYInput = true;
        // Why there is no mask, for the log.
        FString Missing;

        // UFortControllerComponent_MapDiscoverability's map point (11.00 IDB 0x...96B7260): world / MapWidth + 0.5, X and
        // Y swapped, the second flipped when bFlipYInput; here as a pixel of the mask.
        bool WorldToPixel(const FVector& World, int32_t& OutX, int32_t& OutY) const
        {
            const float NormalX = World.X / MapWidth + 0.5f;
            const float U = World.Y / MapWidth + 0.5f;
            const float V = bFlipYInput ? 1.0f - NormalX : NormalX;
            OutX = FMath::FloorToInt(U * SizeX);
            OutY = FMath::FloorToInt(V * SizeY);
            return OutX >= 0 && OutX < SizeX && OutY >= 0 && OutY < SizeY;
        }

        FVector PixelToWorld(float PixelX, float PixelY) const
        {
            const float V = PixelY / SizeY;
            const float NormalX = bFlipYInput ? 1.0f - V : V;
            return FVector((NormalX - 0.5f) * MapWidth, (PixelX / SizeX - 0.5f) * MapWidth, 0.0f);
        }

        bool IsInRegion(const FVector& World, int32_t BitId) const
        {
            int32_t X = 0;
            int32_t Y = 0;
            return Pixels && WorldToPixel(World, X, Y) && Pixels[Y * SizeX + X] == BitId;
        }
    };

    // A plot of the world settings' BuildingFoundationStreamingData: where its foundation stands and its location tags.
    struct FMapPlot
    {
        FVector Location;
        const FGameplayTagContainer* Tags = nullptr;
    };

    // Where UModel keeps its faces (ModelGeometry).
    struct FModelGeometry;

    // A streamed plot, with its level's asset name's words.
    struct FPlot
    {
        FPlace Place;
        TArray<FString> Words;
        // The level instance it streams.
        FName Level;
        // That level, once it has loaded: a level several plots share (14.00's landed Quinjet) has a package name of its own for each.
        const ULevel* Loaded = nullptr;
    };

    // Season 11 on: an actor class of the running world, its name's words, and where its actors stand.
    struct FActorClass
    {
        FString Name;
        TArray<FString> Words;
        UClass* Class = nullptr;
        TArray<FVector> Locations;
        TArray<float> Yaws;
        TArray<FName> Levels;
    };

    // Season 11 on: a place the quest indicator data marks for a tag (UFortQuestIndicatorData): a ChallengeMapPoiData entry
    // (bMapEntry, with its name and, from 13.00, the calendar events it holds during) or a QuestTagToLocationDataTable row.
    struct FQuestLocation
    {
        FName Tag;
        FVector Location;
        FString Text;
        TArray<FString> Events;
        bool bMapEntry = false;
        // The point is where the volume's actor stands, not a marker near its middle (GatherQuestIndicatorData).
        bool bPivot = false;
    };

    // A numbered set of volumes (one tag family): its numbers and the widest of its volumes' own half sizes.
    struct FFamily
    {
        TArray<int32_t> Numbers;
        float Margin = 0.0f;
        // The places (PlaceKeyOf) that hold members told apart by height (FindEndOfPlace), which aren't in Numbers.
        TArray<FString> EndPlaces;
        // The middles of the members whose place the build or 12.61 gives (HasQuestLocations), which aren't in Numbers either:
        // each has the thing of the set nearest to it, so a member Epic saved again gets one of the things left over.
        TArray<FVector> Known;
    };

    // What the world holds that can name a volume's place.
    struct FWorldData
    {
        UWorld* World = nullptr;
        // Every streamed plot, with its level's asset name and that name's words.
        TArray<FPlot> Plots;
        TArray<FCamera> Cameras;
        // Building actors by the last segment of each of their StaticGameplayTags (lower case, so FString's
        // case-insensitive keys match as the std::wstring keys did), for the subjects asked.
        TMap<FString, TArray<FPlace>> TaggedActors;
        FString CameraSource;
        // 9.00+: the plots by the location tags the world settings give them.
        TMap<FName, TArray<FPlace>> TaggedPlots;
        // Every plot the world settings list, tagged or not, as a volume's shape was tested against them (FitToPlots).
        TArray<FMapPlot> MapPlots;
        // 15.00 on: the same list where the map's world settings have no tags, the HLOD sublevel's (FindWithinPlotTags). Apart from
        // MapPlots and TaggedPlots, as the quest indicator data's places are Epic's own and come first.
        TArray<FMapPlot> SublevelPlots;
        // Season 11's sources are used (UsesMapPoiData).
        bool bMapPoiData = false;
        // What this run can't place is tried again when the match starts.
        bool bRetryLater = false;
        // Season 11: the actors of the island's terrain tiles, and the full map's discovery mask.
        TArray<FTerrainActor> Terrain;
        FDiscoveryMask Mask;
        // Season 11 on: every actor class in the world, and the numbered sets by family.
        TArray<FActorClass> ActorClasses;
        TMap<FString, FFamily> Families;
        // By plot (Plots' order): the volumes' subjects of several words that name it in full (lower case). Another volume's
        // single word doesn't take such a plot (12.60's LazyLakeIsland not Apollo_POI_Lazy_Lake, PipePlayground not
        // Apollo_PipePerson).
        TArray<TArray<FString>> PlotNamedBy;
        // Season 11 on: the places the quest indicator data marks (GatherQuestIndicatorData), and where they came from.
        TArray<FQuestLocation> QuestLocations;
        FString QuestSource;
        // UModel::Bounds' offset (ModelBoundsOffset).
        ptrdiff_t ModelBounds = -1;
        const FModelGeometry* Geometry = nullptr;
        // A run for one level shown in the match (AFortPoiVolume::HandleLevelShown): only its actors are walked.
        const ULevel* OnlyLevel = nullptr;
        // The boxes of the volumes already placed (Epic's brush or Core's), by the place their Athena.Location tags name
        // (PlaceKeyOf: Athena.Location.UnnamedPOI.BigBridge.Blue -> bigbridgeblue), for FindKindInPlace.
        TMap<FString, TArray<FBox>> PlacedPlaces;
        // Where the actors of those volumes stand, for the ones whose own location is known (FResolved::bPivot).
        TMap<FString, FVector> PlacedPivots;
        // Season 11 on: the volumes by their first tag, in order of name (13.00's two SlurpVat volumes).
        TMap<FName, TArray<const AFortPoiVolume*>> SameTag;

        // Whether the build marks locations for tags. Season 13's rules rest on it: they were checked against 12.61's own
        // volumes, and the builds without it (all of Season 11, 12.00) keep the places Season 11's plot tags and landmarks give.
        bool HasQuestLocations() const { return QuestLocations.Num() > 0; }
    };
}

// Season 11's map discovery is the gate for the world settings' plot tags (see the top of this file).
static bool UsesMapPoiData()
{
    return UFortControllerComponent_MapDiscoverability::IsAvailable() && AFortWorldSettings::HasBuildingFoundationTags();
}

// EngineDefines.h: half the world's size, the farthest a location can be from the origin on any axis.
static constexpr float HALF_WORLD_MAX = 1048576.0f;

// A POI of Season 11's map: the volumes UFortControllerComponent_MapDiscoverability's init (0x...96B2D90, IDA
// 13337) lists, those with a location tag under Athena.Location.POI or Athena.Location.UnnamedPOI (Season 13 spells half
// of its new ones UnNamedPOI, the same FName to the game's own test).
static bool IsMapPoi(const AFortPoiVolume* Volume)
{
    return Volume->LocationTags.GameplayTags.ContainsByPredicate([](const FGameplayTag& Tag)
    {
        const FString Name = Tag.TagName.ToString();
        return Name.StartsWith(L"Athena.Location.POI.", ESearchCase::CaseSensitive) || Name.StartsWith(L"Athena.Location.UnnamedPOI.", ESearchCase::IgnoreCase);
    });
}

// The world's actors of the class, or only the level's: a match has hundreds of thousands, player builds with them.
template <class T>
static TArray<AActor*> GetActorsOf(UWorld* World, const ULevel* OnlyLevel)
{
    if (!OnlyLevel)
    {
        return UGameplayStatics::GetAllActorsOfClass(World, T::StaticClass());
    }
    TArray<AActor*> Found;
    TArray<AActor*>& Actors = OnlyLevel->GetActors();
    for (AActor* Actor : Actors)
    {
        if (Actor && Cast<T>(Actor))
        {
            Found.Add(Actor);
        }
    }
    return Found;
}

static void GatherPlots(UWorld* World, FWorldData& Data)
{
    // By foundation name: where the world settings put that name, and its tags (a name repeats across sublevels).
    TMap<FName, TArray<int32_t>> PlotTags;
    TSet<int32_t> Untaken;
    AFortWorldSettings* Settings = !Data.OnlyLevel && AFortWorldSettings::HasBuildingFoundationTags() ? Cast<AFortWorldSettings>(reinterpret_cast<UObject*>(World->GetWorldSettings(false, false))) : nullptr;
    if (Settings)
    {
        TStructArray<FBuildingFoundationStreamingData>& StreamingData = Settings->BuildingFoundationStreamingData;
        for (int32_t Index = 0; Index < StreamingData.Num(); ++Index)
        {
            FBuildingFoundationStreamingData& Entry = StreamingData[Index];
            FGameplayTagContainer& Tags = Entry.GameplayTags;
            Data.MapPlots.Add({ Entry.FoundationLocation, &Tags });
            if (Tags.Num() > 0)
            {
                PlotTags.FindOrAdd(Entry.FoundationName).Add(Index);
                Untaken.Add(Index);
            }
        }
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, ABuildingFoundation::StaticClass()))
    {
        ABuildingFoundation* Foundation = static_cast<ABuildingFoundation*>(Actor);
        const FName LevelToStream = Foundation ? Foundation->LevelToStream : FName();
        const ULevelStreaming* const Streaming = Foundation && ABuildingFoundation::HasLevelStreamInfo() ? static_cast<ULevelStreaming*>(Foundation->LevelStreamInfo) : nullptr;
        const ULevel* const Loaded = Streaming ? static_cast<ULevel*>(Streaming->LoadedLevel) : nullptr;
        if (LevelToStream.IsNone() || (Data.OnlyLevel && Loaded != Data.OnlyLevel))
        {
            continue;
        }
        const FString Name = LevelAssetName(LevelToStream.ToString());
        const FVector Location = Foundation->GetTransform().Translation;
        FPlace Plot{ Name, PlotBox(Foundation, Foundation->GetTransform()), Location };
        Plot.bFoundation = true;
        Plot.Yaw = Foundation->GetTransform().Rotation.Rotator().Yaw;
        const FGameplayTagContainer* Tags = nullptr;
        const TArray<int32_t>* Entries = PlotTags.Find(Foundation->GetFName());
        for (int32_t Index = 0; Entries && Index < Entries->Num() && !Tags; ++Index)
        {
            const FMapPlot& MapPlot = Data.MapPlots[(*Entries)[Index]];
            if ((MapPlot.Location - Location).SizeSquared() <= 100.0f * 100.0f)
            {
                Tags = MapPlot.Tags;
                Untaken.Remove((*Entries)[Index]);
            }
        }
        Plot.bTagged = Tags != nullptr;
        for (int32_t Index = 0; Tags && Index < Tags->GameplayTags.Num(); ++Index)
        {
            Data.TaggedPlots.FindOrAdd(Tags->GameplayTags[Index].TagName).Add(Plot);
        }
        Data.Plots.Add({ Plot, Words(Name), LevelToStream, Loaded });
    }
    const bool bSublevels = !Data.OnlyLevel && PlotTags.Num() == 0 && Packed::Changelist() >= Season15Changelist && AFortWorldSettings::HasBuildingFoundationTags();
    for (ULevelStreaming* const Streaming : bSublevels ? static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels) : TArray<ULevelStreaming*>())
    {
        // A level's world settings are the first of its actors. The engine's actor iterators leave out a sublevel's.
        const ULevel* const Level = Streaming ? static_cast<ULevel*>(Streaming->LoadedLevel) : nullptr;
        AFortWorldSettings* const SublevelSettings = Level && Level->GetActors().Num() > 0 && Level->GetActors()[0] ? Cast<AFortWorldSettings>(Level->GetActors()[0]) : nullptr;
        if (!SublevelSettings)
        {
            continue;
        }
        TStructArray<FBuildingFoundationStreamingData>& StreamingData = SublevelSettings->BuildingFoundationStreamingData;
        for (int32_t Plot = 0; Plot < StreamingData.Num(); ++Plot)
        {
            FBuildingFoundationStreamingData& Entry = StreamingData[Plot];
            FGameplayTagContainer& Tags = Entry.GameplayTags;
            Data.SublevelPlots.Add({ Entry.FoundationLocation, &Tags });
        }
    }
    // A tagged plot that streams no level now (9.00's The Block, whose level changes): its foundation's location.
    for (const int32_t Index : Untaken)
    {
        const FMapPlot& MapPlot = Data.MapPlots[Index];
        FPlace Place{ L"a plot without a level", FBox(MapPlot.Location, MapPlot.Location), MapPlot.Location };
        Place.bTagged = true;
        for (const FGameplayTag& Tag : MapPlot.Tags->GameplayTags)
        {
            Data.TaggedPlots.FindOrAdd(Tag.TagName).Add(Place);
        }
    }
}

// The arena cameras: those in the world, or, when the world has none, those of the persistent map's sublevels that
// aren't loaded (3.0's Athena_CameraLocations streams only on demand). Such a level is loaded as a package and read;
// it isn't added to the world.
static void GatherCameras(UWorld* World, FWorldData& Data)
{
    UClass* CameraClass = AFortArenaCamera::StaticClass();
    if (!CameraClass)
    {
        return;
    }
    const auto Add = [&Data](AActor* Actor, const FVector& Location)
    {
        AFortArenaCamera* Camera = static_cast<AFortArenaCamera*>(Actor);
        Data.Cameras.Add({ Actor->GetName(), Location, Camera->HasCameraZone() ? FGameplayTag(Camera->CameraZone).TagName : FName() });
    };
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, CameraClass))
    {
        Add(Actor, Actor->GetTransform().Translation);
    }
    if (Data.Cameras.Num() > 0)
    {
        Data.CameraSource = L"the world";
        return;
    }
    for (ULevelStreaming* Streaming : static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels))
    {
        if (!Streaming || Streaming->LoadedLevel)
        {
            continue;
        }
        const FString Path = static_cast<const TAssetPtr<UWorld>&>(Streaming->WorldAsset).ToStringReference().ToString();
        // Levels a foundation streams are /Temp/ instances, picked and loaded by the game itself.
        if (Path.IsEmpty() || Path.StartsWith(L"/Temp/", ESearchCase::CaseSensitive))
        {
            continue;
        }
        UWorld* LevelWorld = LoadObject<UWorld>(nullptr, *Path, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet));
        ULevel* Level = LevelWorld ? static_cast<ULevel*>(LevelWorld->PersistentLevel) : nullptr;
        if (!Level)
        {
            continue;
        }
        const FTransform LevelTransform = Streaming->LevelTransform;
        const int32_t Before = Data.Cameras.Num();
        for (AActor* Actor : Level->GetActors())
        {
            USceneComponent* Root = Actor && Actor->IsA(CameraClass) ? static_cast<USceneComponent*>(Actor->RootComponent) : nullptr;
            if (Root)
            {
                Add(Actor, LevelTransform.TransformPosition(Root->RelativeLocation));
            }
        }
        if (Data.Cameras.Num() > Before)
        {
            int32_t Slash = -1;
            Path.FindLastChar(L'/', Slash);
            Data.CameraSource += Data.CameraSource.IsEmpty() ? L"" : L", ";
            Data.CameraSource += Path.Mid(Slash + 1);
        }
    }
}

static void GatherTaggedActors(UWorld* World, const TSet<FString>& Subjects, FWorldData& Data)
{
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, ABuildingActor::StaticClass()))
    {
        ABuildingActor* Building = static_cast<ABuildingActor*>(Actor);
        if (!Building)
        {
            continue;
        }
        for (const FGameplayTag& Tag : static_cast<FGameplayTagContainer&>(Building->StaticGameplayTags).GameplayTags)
        {
            const FString TagName = Tag.TagName.ToString();
            int32_t Dot = -1;
            TagName.FindLastChar(L'.', Dot);
            const FString Leaf = TagName.Mid(Dot + 1).ToLower();
            if (Subjects.Contains(Leaf))
            {
                Data.TaggedActors.FindOrAdd(Leaf).Add({ Actor->GetName(), ActorBox(Actor) });
                break;
            }
        }
    }
}

// The persistent map's package ("/Game/Athena/Apollo/Maps/Apollo_Terrain").
static FString WorldPackageName(UWorld* World)
{
    const UObject* Package = reinterpret_cast<UObject*>(World)->GetOutermost();
    return Package ? Package->GetName() : FString();
}

static FString TerrainTilePrefix(UWorld* World)
{
    const FString WorldPackage = WorldPackageName(World);
    int32_t Slash = -1;
    WorldPackage.FindLastChar(L'/', Slash);
    return WorldPackage.Mid(Slash + 1) + L"_Sub_";
}

// Season 11's terrain tiles: the loaded streaming levels named <persistent map>_Sub_<tile>.
static void GatherTerrain(UWorld* World, FWorldData& Data)
{
    const FString TilePrefix = TerrainTilePrefix(World);
    for (ULevelStreaming* Streaming : static_cast<TArray<ULevelStreaming*>&>(World->StreamingLevels))
    {
        ULevel* Level = Streaming ? static_cast<ULevel*>(Streaming->LoadedLevel) : nullptr;
        const UObject* Package = Level ? reinterpret_cast<UObject*>(Level)->GetOutermost() : nullptr;
        const FString Asset = Package ? LevelAssetName(Package->GetName()) : FString();
        if (!Asset.StartsWith(*TilePrefix, ESearchCase::CaseSensitive))
        {
            continue;
        }
        // 11.00's instances end in a hash (/Temp/.../Apollo_Terrain_Sub_H7_5c33da7e): the tile is the word before it.
        const int32_t TileEnd = Asset.Find(L"_", ESearchCase::CaseSensitive, ESearchDir::FromStart, TilePrefix.Len());
        const FString Tile = Asset.Mid(TilePrefix.Len(), TileEnd < 0 ? INT_MAX : TileEnd - TilePrefix.Len());
        // A loaded level's actors are already moved by its transform, and a root has no parent: its relative
        // location is where it stands.
        for (AActor* Actor : Level->GetActors())
        {
            USceneComponent* Root = Actor ? static_cast<USceneComponent*>(Actor->RootComponent) : nullptr;
            if (Root)
            {
                Data.Terrain.Add({ Actor, Actor->GetClass()->GetName(), Tile, Root->RelativeLocation });
            }
        }
    }
}

// Every actor class of the running world with where its actors stand (a root without a parent: its relative location),
// for the volumes named for a prop rather than a plot (ResolveByName).
static void GatherActorClasses(UWorld* World, FWorldData& Data)
{
    TMap<UClass*, int32_t> Indices;
    UClass* VolumeClass = AFortPoiVolume::StaticClass();
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, AActor::StaticClass()))
    {
        USceneComponent* Root = Actor ? static_cast<USceneComponent*>(Actor->RootComponent) : nullptr;
        UClass* Class = Root && !Root->AttachParent ? Actor->GetClass() : nullptr;
        if (!Class || Class == VolumeClass)
        {
            continue;
        }
        const int32_t* Found = Indices.Find(Class);
        const int32_t Index = Found ? *Found : Data.ActorClasses.Num();
        if (!Found)
        {
            Indices.Add(Class, Index);
            const FString Name = Class->GetName();
            Data.ActorClasses.Add({ Name, Words(Name), Class });
        }
        Data.ActorClasses[Index].Locations.Add(Root->RelativeLocation);
        Data.ActorClasses[Index].Yaws.Add(Actor->GetTransform().Rotation.Rotator().Yaw);
        Data.ActorClasses[Index].Levels.Add(Actor->GetOutermost()->GetFName());
    }
}

// A texture's top mip as its cooked package holds it inline (BULKDATA_ForceInlinePayload), read through the pak
// platform file. FUntypedBulkData's header (UE 4.24, without BULKDATA_Size64Bit) is the flags, the element count and
// the size on disk (int32 each), then the offset in the file (int64), counted from the start of the .uasset with the
// .uexp after it; the payload follows. The header is found by those values themselves, not by the export's layout: an
// int32 pair equal to the pixel count, then the offset of the bytes right after it (12.60's mask: flags 0x48, 1048576
// twice, 0x506 = its .uasset's 966 bytes + 320 in the .uexp). /Game/ is the project's content folder
// (../../../FortniteGame/Content/, as FPackageName maps it for every build).
static bool ReadInlineTopMip(const FString& PackageName, int32_t Count, TArray<uint8_t>& OutPixels, FString& OutWhy)
{
    constexpr uint32_t BULKDATA_ForceInlinePayload = 0x40;
    constexpr int64_t HeaderSize = 4 + 4 + 4 + 8;
    IPlatformFile* PakFile = Count > 0 && Finder::ResolvePakPlatformFileMount() ? FPlatformFileManager::Get().FindPlatformFile(FPakPlatformFile::GetTypeName()) : nullptr;
    if (!PakFile || !PackageName.StartsWith(L"/Game/", ESearchCase::CaseSensitive))
    {
        OutWhy = L"and no pak platform file to read its package";
        return false;
    }
    const FString File = L"../../../FortniteGame/Content/" + PackageName.Mid(6);
    const auto ReadAll = [PakFile](const FString& Filename, int64_t& OutSize, TArray<uint8_t>* OutBytes)
    {
        IFileHandle* Handle = PakFile->OpenRead(*Filename);
        if (!Handle)
        {
            return false;
        }
        OutSize = Handle->Size();
        bool bRead = OutSize >= 0;
        if (bRead && OutBytes)
        {
            bRead = OutSize <= 64 * 1024 * 1024 && Handle->Seek(0);
            if (bRead)
            {
                OutBytes->Empty();
                OutBytes->AddUninitialized(static_cast<int32_t>(OutSize));
                bRead = Handle->Read(OutBytes->GetData(), OutSize);
            }
        }
        Handle->Release();
        return bRead;
    };
    int64_t SummarySize = 0;
    int64_t ExportsSize = 0;
    TArray<uint8_t> Exports;
    // 14.40's IoStore container has the package as one chunk, without the .uasset's header, whose size the offset
    // still counts: there the flag and the two counts have to do.
    const bool bContainer = reinterpret_cast<FPakPlatformFile*>(PakFile)->ReadContainerFile(File + L".uasset", Exports);
    if (bContainer)
    {
        ExportsSize = Exports.Num();
    }
    else if (!ReadAll(File + L".uasset", SummarySize, nullptr) || !ReadAll(File + L".uexp", ExportsSize, &Exports))
    {
        OutWhy = FString::Printf(L"and its package %s.uasset/.uexp can't be read through the pak platform file", *File);
        return false;
    }
    for (int64_t At = 0; At + HeaderSize + Count <= ExportsSize; ++At)
    {
        int32_t Header[3];
        int64_t Offset = 0;
        std::memcpy(Header, Exports.GetData() + At, sizeof(Header));
        if (Header[1] != Count || Header[2] != Count || !(static_cast<uint32_t>(Header[0]) & BULKDATA_ForceInlinePayload))
        {
            continue;
        }
        std::memcpy(&Offset, Exports.GetData() + At + sizeof(Header), sizeof(Offset));
        if (bContainer ? Offset > 0 : Offset == SummarySize + At + HeaderSize)
        {
            OutPixels.Empty();
            OutPixels.AddUninitialized(Count);
            std::memcpy(OutPixels.GetData(), Exports.GetData() + At + HeaderSize, static_cast<size_t>(Count));
            return true;
        }
    }
    OutWhy = FString::Printf(L"and its package's %lld bytes of exports have no inline payload of %d bytes", ExportsSize, Count);
    return false;
}

// Season 11's discovery mask: <persistent map>_Minimap_Discoverabilty in the map's UI folder (11.00's
// /Game/Athena/Apollo/Maps/UI/Apollo_Terrain_Minimap_Discoverabilty, the texture MF_DiscoverabilityPOIUnpack samples),
// read on the CPU, with the in-game map's width as AFortInGameMapManager has it.
static void GatherDiscoveryMask(UWorld* World, FWorldData& Data)
{
    FDiscoveryMask& Mask = Data.Mask;
    const FString WorldPackage = WorldPackageName(World);
    int32_t Slash = -1;
    WorldPackage.FindLastChar(L'/', Slash);
    const FString Name = WorldPackage.Mid(Slash + 1) + L"_Minimap_Discoverabilty";
    const FString Path = WorldPackage.Left(Slash < 0 ? INT_MAX : Slash) + L"/UI/" + Name + L"." + Name;
    UTexture2D* Texture = UTexture2D::StaticClass() ? LoadObject<UTexture2D>(nullptr, *Path, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet)) : nullptr;
    Mask.Pixels = Texture ? Texture->GetTopMipBytes(Mask.SizeX, Mask.SizeY) : nullptr;
    FString PackageSource;
    if (!Mask.Pixels && Texture)
    {
        // 12.60: the mip's TexelData is gone by now (the mask's bulk data is BULKDATA_SingleUse | ForceInlinePayload, 0x48,
        // given up once read), so its pixels are read again from the texture's own package, as the loader read them.
        const FTexturePlatformData* Platform = Texture->GetPlatformData();
        FString Why;
        if (Platform && Platform->PixelFormat == PF_G8 && ReadInlineTopMip(WorldPackage.Left(Slash < 0 ? INT_MAX : Slash) + L"/UI/" + Name, Platform->SizeX * Platform->SizeY, Mask.PackageBytes, Why))
        {
            Mask.SizeX = Platform->SizeX;
            Mask.SizeY = Platform->SizeY;
            Mask.Pixels = Mask.PackageBytes.GetData();
            PackageSource = L" from its package (no top mip in memory)";
        }
        else
        {
            Mask.Missing = FString::Printf(L"%s has no one-byte top mip in memory, %s", *Name, Platform && Platform->PixelFormat == PF_G8 ? *Why : L"nor one-byte platform data");
            return;
        }
    }
    if (!Mask.Pixels)
    {
        Mask.Missing = FString::Printf(L"no %s", *Path);
        return;
    }

    // MapWorldScale as AFortInGameMapManager sets it (0x...9778AA0): the playlist's MapScaleOverride above 0,
    // otherwise the world settings'. MapLayerSize from the map's manager, or the class's own while none is spawned.
    AFortInGameMapManager* Manager = nullptr;
    if (UClass* ManagerClass = AFortInGameMapManager::StaticClass())
    {
        for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, ManagerClass))
        {
            Manager = static_cast<AFortInGameMapManager*>(Actor);
            break;
        }
        Manager = Manager ? Manager : static_cast<AFortInGameMapManager*>(ManagerClass->GetDefaultObject(false));
    }
    float MapWorldScale = Manager ? static_cast<float>(Manager->MapWorldScale) : 0.0f;
    if (MapWorldScale <= 0.0f)
    {
        AFortGameStateAthena* GameState = Cast<AFortGameStateAthena>(reinterpret_cast<UObject*>(World->GetGameState()));
        UFortPlaylistAthena* Playlist = GameState && AFortGameStateAthena::HasCurrentPlaylist() ? GameState->GetCurrentPlaylist() : nullptr;
        AFortWorldSettings* Settings = Cast<AFortWorldSettings>(reinterpret_cast<UObject*>(World->GetWorldSettings(false, false)));
        const float Override = Playlist ? static_cast<float>(Playlist->MapScaleOverride) : 0.0f;
        MapWorldScale = Override > 0.0f ? Override : Settings ? static_cast<float>(Settings->MapWorldScale) : 0.0f;
    }
    const int32_t MapLayerSize = Manager ? static_cast<int32_t>(Manager->MapLayerSize) : 0;
    Mask.MapWidth = MapWorldScale * static_cast<float>(MapLayerSize);
    UObject* Discoverability = UFortControllerComponent_MapDiscoverability::StaticClass()->GetDefaultObject(false);
    Mask.bFlipYInput = Discoverability ? static_cast<bool>(static_cast<UFortControllerComponent_MapDiscoverability*>(Discoverability)->bFlipYInput) : true;
    if (Mask.MapWidth <= 0.0f)
    {
        Mask.Pixels = nullptr;
        Mask.Missing = FString::Printf(L"no map width (MapWorldScale %g, MapLayerSize %d)", MapWorldScale, MapLayerSize);
        return;
    }
    UE_LOG(LogFort, Log, TEXT("POI: %s (%d x %d) read%s; the map is %.0f wide (MapWorldScale %g x MapLayerSize %d), flipped: %s"), *Name, Mask.SizeX, Mask.SizeY, *PackageSource,
        Mask.MapWidth, MapWorldScale, MapLayerSize, Mask.bFlipYInput ? TEXT("true") : TEXT("false"));
}

// The terrain actors of a class (by its name), on one tile when Tile is given.
static TArray<const FTerrainActor*> TerrainActorsOf(const FWorldData& Data, const FString& ClassName, const FString& Tile = FString())
{
    TArray<const FTerrainActor*> Found;
    for (const FTerrainActor& Terrain : Data.Terrain)
    {
        if (Terrain.ClassName.Equals(ClassName) && (Tile.IsEmpty() || Terrain.Tile.Equals(Tile)))
        {
            Found.Add(&Terrain);
        }
    }
    return Found;
}

static const FTerrainActor* Highest(const TArray<const FTerrainActor*>& Actors)
{
    const FTerrainActor* Top = nullptr;
    for (const FTerrainActor* Terrain : Actors)
    {
        Top = !Top || Terrain->Location.Z > Top->Location.Z ? Terrain : Top;
    }
    return Top;
}

static float MedianZ(const TArray<const FTerrainActor*>& Actors)
{
    TArray<float> Heights;
    for (const FTerrainActor* Terrain : Actors)
    {
        Heights.Add(Terrain->Location.Z);
    }
    Sort(Heights.GetData(), Heights.Num(), [](float A, float B) { return A < B; });
    return Heights.Num() > 0 ? Heights[Heights.Num() / 2] : 0.0f;
}

// The middle of the actors in X and Y (their medians), on the lowest of them.
static FVector MiddleOnLowest(const TArray<const FTerrainActor*>& Actors)
{
    TArray<float> Xs;
    TArray<float> Ys;
    float Lowest = Actors.Num() > 0 ? Actors[0]->Location.Z : 0.0f;
    for (const FTerrainActor* Terrain : Actors)
    {
        Xs.Add(Terrain->Location.X);
        Ys.Add(Terrain->Location.Y);
        Lowest = FMath::Min(Lowest, Terrain->Location.Z);
    }
    Sort(Xs.GetData(), Xs.Num(), [](float A, float B) { return A < B; });
    Sort(Ys.GetData(), Ys.Num(), [](float A, float B) { return A < B; });
    return Actors.Num() > 0 ? FVector(Xs[Xs.Num() / 2], Ys[Ys.Num() / 2], Lowest) : FVector();
}

// The volume's DiscoverMinimapBitId (its UFortPoi_DiscoverableComponent), 0 without one.
static int32_t DiscoverMinimapBitIdOf(const AFortPoiVolume* Volume)
{
    if (!UFortPoi_DiscoverableComponent::IsAvailable())
    {
        return 0;
    }
    for (UActorComponent* Component : Volume->GetComponentsByClass(UFortPoi_DiscoverableComponent::StaticClass()))
    {
        return Component ? static_cast<int32_t>(static_cast<UFortPoi_DiscoverableComponent*>(Component)->DiscoverMinimapBitId) : 0;
    }
    return 0;
}

// The highest point of the landscape on a terrain tile (Mount F8 is on F8, Mount H7 on H7): the tile's plot walked with
// line traces, then the ground around the highest.
static bool FindTileSummit(const FWorldData& Data, const FString& Tile, FVector& OutSummit)
{
    const FString TileName = TerrainTilePrefix(Data.World) + Tile;
    const FPlot* Plot = Data.Plots.FindByPredicate([&TileName](const FPlot& Entry)
    {
        const FString& Name = Entry.Place.Name;
        return Name.StartsWith(*TileName, ESearchCase::CaseSensitive) && (Name.Len() == TileName.Len() || Name[TileName.Len()] == L'_');
    });
    if (!Plot)
    {
        return false;
    }
    bool bFound = false;
    const auto Walk = [&Data, &OutSummit, &bFound](const FBox& Area, float Step)
    {
        for (float X = Area.Min.X; X <= Area.Max.X; X += Step)
        {
            for (float Y = Area.Min.Y; Y <= Area.Max.Y; Y += Step)
            {
                FVector Hit;
                UObject* HitActor = nullptr;
                UObject* HitComponent = nullptr;
                const bool bHit = UKismetSystemLibrary::LineTraceSingle(reinterpret_cast<UObject*>(Data.World), FVector(X, Y, 100000.0f), FVector(X, Y, -100000.0f), 0, false, false, Hit,
                    HitActor, HitComponent);
                const bool bLandscape = bHit && HitActor && HitActor->GetClass()->GetName().StartsWith(L"Landscape", ESearchCase::CaseSensitive);
                if (bLandscape && (!bFound || Hit.Z > OutSummit.Z))
                {
                    OutSummit = Hit;
                    bFound = true;
                }
            }
        }
    };
    constexpr float CoarseStep = 512.0f;
    Walk(Plot->Place.Box, CoarseStep);
    if (bFound)
    {
        const FVector Around(CoarseStep, CoarseStep, 0.0f);
        const FVector Coarse = OutSummit;
        Walk(FBox(Coarse - Around, Coarse + Around), CoarseStep / 8.0f);
    }
    return bFound;
}

// Stumpy Ridge is an area, not a prop: the centroid of its region of the discovery mask, on the median height of the
// terrain actors in the region (stumps, pines, rocks). Mount F8, where its landscape gave no summit (FindTileSummit):
// the highest climbing flag (Soccer_Corner_Flag) in its region. Without the mask: Mount F8's highest flag on its
// own tile (the mountains are named for the 8x8 terrain tiles), the middle of Stumpy Ridge's tree stumps.
static bool FindMaskRegionLandmark(const AFortPoiVolume* Volume, const FString& Key, const FSubject& Subject, const FWorldData& Data, FVector& OutLocation, FString& OutSource)
{
    const bool bMountain = Key.Equals(L"mountf8");
    const int32_t BitId = DiscoverMinimapBitIdOf(Volume);
    const FDiscoveryMask& Mask = Data.Mask;
    double SumX = 0.0;
    double SumY = 0.0;
    int64_t Count = 0;
    for (int32_t Y = 0; Mask.Pixels && BitId > 0 && Y < Mask.SizeY; ++Y)
    {
        for (int32_t X = 0; X < Mask.SizeX; ++X)
        {
            if (Mask.Pixels[Y * Mask.SizeX + X] == BitId)
            {
                SumX += X + 0.5;
                SumY += Y + 0.5;
                ++Count;
            }
        }
    }
    if (Count > 0)
    {
        OutLocation = Mask.PixelToWorld(static_cast<float>(SumX / Count), static_cast<float>(SumY / Count));
        TArray<const FTerrainActor*> Inside;
        TArray<const FTerrainActor*> Flags;
        for (const FTerrainActor& Terrain : Data.Terrain)
        {
            if (Mask.IsInRegion(Terrain.Location, BitId))
            {
                Inside.Add(&Terrain);
                if (Terrain.ClassName.Equals(L"Soccer_Corner_Flag_C"))
                {
                    Flags.Add(&Terrain);
                }
            }
        }
        const FTerrainActor* TopFlag = bMountain ? Highest(Flags) : nullptr;
        OutLocation = TopFlag ? TopFlag->Location : FVector(OutLocation.X, OutLocation.Y, MedianZ(Inside));
        OutSource = FString::Printf(L"discovery mask region %d (%lld pixels), %s of the %d terrain actors in it", BitId, Count,
            TopFlag ? L"the highest climbing flag" : L"its middle on the median height", Inside.Num());
        return true;
    }

    const FString Why = Mask.Pixels ? FString::Printf(L"region %d is empty", BitId) : Mask.Missing;
    const TArray<const FTerrainActor*> Fallback = bMountain ? TerrainActorsOf(Data, L"Soccer_Corner_Flag_C", Subject.Name.Mid(5))
        : TerrainActorsOf(Data, L"Apollo_Forest_Stump_01_C");
    if (Fallback.Num() == 0)
    {
        return false;
    }
    OutLocation = bMountain ? Highest(Fallback)->Location : MiddleOnLowest(Fallback);
    OutLocation.Z = bMountain ? OutLocation.Z : MedianZ(Fallback);
    OutSource = FString::Printf(L"%s of %d %s (no discovery mask: %s)", bMountain ? L"the highest" : L"the middle", Fallback.Num(),
        bMountain ? L"climbing flags on its tile" : L"tree stumps", *Why);
    return true;
}

static bool IsTerrainTile(const FWorldData& Data, const FPlace& Place);

// The plots of the levels that fit, switched on or not. A plot that is off (a calendar's, 14.00's Quinjet landing sites) has no
// LevelToStream, so it isn't in FWorldData::Plots: its foundation's own list of levels names it.
static TArray<FPlace> PlotsOnOrOff(UWorld* World, TFunctionRef<bool(const TArray<FString>&)> Fits)
{
    TArray<FPlace> Found;
    if (!ABuildingFoundation::HasAdditionalWorlds())
    {
        return Found;
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, ABuildingFoundation::StaticClass()))
    {
        ABuildingFoundation* Foundation = static_cast<ABuildingFoundation*>(Actor);
        for (int32_t Index = 0; Foundation && Index < Foundation->AdditionalWorlds.Num(); ++Index)
        {
            FString Path = Foundation->AdditionalWorlds[Index].ObjectID.AssetPathName.ToString();
            int32_t Dot = -1;
            if (Path.FindLastChar(L'.', Dot))
            {
                Path = Path.Left(Dot);
            }
            int32_t Slash = -1;
            Path.FindLastChar(L'/', Slash);
            const FString Name = Path.Mid(Slash + 1);
            if (Fits(Words(Name)))
            {
                FPlace Plot{ Name, PlotBox(Foundation, Foundation->GetTransform()), Foundation->GetTransform().Translation };
                Plot.bFoundation = true;
                Plot.Yaw = Foundation->GetTransform().Rotation.Rotator().Yaw;
                Found.Add(Plot);
                break;
            }
        }
    }
    return Found;
}

namespace
{
    // A plain mesh actor of the running world: only its mesh names it.
    struct FMeshActor
    {
        FString Mesh;
        FBox Box;
        FName Level;
    };
}

// The plain mesh actors whose mesh's name starts with MeshPrefix, only those in Level if one is given.
static TArray<FMeshActor> MeshActorsOf(UWorld* World, const wchar_t* MeshPrefix, const FName& Level = FName())
{
    TArray<FMeshActor> Found;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, AStaticMeshActor::StaticClass()))
    {
        UStaticMeshComponent* const Component = Actor ? static_cast<UStaticMeshComponent*>(static_cast<AStaticMeshActor*>(Actor)->StaticMeshComponent) : nullptr;
        const UObject* const Mesh = Component ? reinterpret_cast<const UObject*>(static_cast<UStaticMesh*>(Component->StaticMesh)) : nullptr;
        if (Mesh && (Level.IsNone() || Actor->GetOutermost()->GetFName() == Level) && Mesh->GetName().StartsWith(MeshPrefix, ESearchCase::CaseSensitive))
        {
            Found.Add({ Mesh->GetName(), ActorBox(Actor), Actor->GetOutermost()->GetFName() });
        }
    }
    return Found;
}

// 14.00's Vault of Doom, under the football pitch: the floor and walls of the vault behind Doom's own keycard lock.
static FBox DoomsVault(const FWorldData& Data)
{
    const FActorClass* const Lock = Data.ActorClasses.FindByPredicate([](const FActorClass& Class) { return Class.Name.Equals(L"BGA_Athena_Keycard_Lock_Date_C"); });
    FBox Room;
    for (const FActorClass& Class : Data.ActorClasses)
    {
        for (int32_t Index = 0; Lock && Lock->Levels.Num() == 1 && Class.Name.StartsWith(L"Apollo_Vault_", ESearchCase::CaseSensitive) && Index < Class.Locations.Num(); ++Index)
        {
            if (Class.Levels[Index] == Lock->Levels[0])
            {
                Room += Class.Locations[Index];
            }
        }
    }
    return Room;
}

// A Season 11 landmark no plot is tagged for (11.00's eight UnnamedPOI volumes), found in the running world: where
// it stands (X, Y and the ground or summit Z) and what that came from. The volumes' own shapes and places are cooked
// out, so each source is the landmark itself.
static bool FindSeason11Landmark(const AFortPoiVolume* Volume, const FSubject& Subject, const FWorldData& Data, FVector& OutLocation, FString& OutSource, bool& bOutPivot)
{
    const FString Key = Subject.Name.ToLower();
    // The mountains named for their terrain tile: the volume is 40 m wide, so it stands on the summit itself, not on the
    // props near it (11.11: Mount F8's highest flag is 2,500 from its summit, Mount H7's highest snow effect 3,100).
    if (Key.Len() == 7 && Key.StartsWith(L"mount", ESearchCase::CaseSensitive) && FindTileSummit(Data, Subject.Name.Mid(5), OutLocation))
    {
        OutSource = FString::Printf(L"the landscape's highest point on tile %s", *Subject.Name.Mid(5));
        return true;
    }
    if (Key.Equals(L"mountf8") || Key.Equals(L"stumpyridge"))
    {
        return FindMaskRegionLandmark(Volume, Key, Subject, Data, OutLocation, OutSource);
    }
    // Mount H7: its summit, the highest of the summit snow effects (BP_Apollo_SnowSmoke) on terrain tile H7.
    if (Key.Equals(L"mounth7"))
    {
        const TArray<const FTerrainActor*> Snow = TerrainActorsOf(Data, L"BP_Apollo_SnowSmoke_C", Subject.Name.Mid(5));
        const FTerrainActor* Top = Highest(Snow);
        OutLocation = Top ? Top->Location : FVector();
        OutSource = Top ? FString::Printf(L"the highest of %d summit snow effects on tile %s (%s)", Snow.Num(), *Top->Tile, *Top->Actor->GetName()) : FString();
        return Top != nullptr;
    }
    // Mount Kay, the island's highest point: the flagpole (and chest) on its summit, the highest flagpole.
    if (Key.Equals(L"tallestmountain"))
    {
        const TArray<const FTerrainActor*> Poles = TerrainActorsOf(Data, L"Apollo_Flagpole_01_C");
        const FTerrainActor* Top = Highest(Poles);
        OutLocation = Top ? Top->Location : FVector();
        OutSource = Top ? FString::Printf(L"the highest of %d flagpoles (tile %s)", Poles.Num(), *Top->Tile) : FString();
        return Top != nullptr;
    }
    // The lone armchair on its rock pillar, the only one on the terrain.
    if (Key.Equals(L"chair"))
    {
        const TArray<const FTerrainActor*> Chairs = TerrainActorsOf(Data, L"Athena_Prop_Living_EasyChair_02_C");
        const FTerrainActor* Top = Highest(Chairs);
        OutLocation = Top ? Top->Location : FVector();
        OutSource = Top ? FString::Printf(L"the armchair Athena_Prop_Living_EasyChair_02 (tile %s, %d on the terrain)", *Top->Tile, Chairs.Num()) : FString();
        return Top != nullptr;
    }
    // Bob's Bluff: the shipping containers painted with Bob's face (TextureData TD_Athena_Container_Bob*), their
    // middle, on the lowest.
    if (Key.Equals(L"bobsbluff"))
    {
        TArray<const FTerrainActor*> Bobs;
        for (const FTerrainActor& Terrain : Data.Terrain)
        {
            ABuildingSMActor* Building = ABuildingSMActor::HasTextureData() ? Cast<ABuildingSMActor>(reinterpret_cast<UObject*>(Terrain.Actor)) : nullptr;
            for (int32_t Index = 0; Building && Index < 4; ++Index)
            {
                const UObject* Texture = Building->GetTextureData(Index);
                if (Texture && Texture->GetName().StartsWith(L"TD_Athena_Container_Bob", ESearchCase::CaseSensitive))
                {
                    Bobs.Add(&Terrain);
                    break;
                }
            }
        }
        OutLocation = MiddleOnLowest(Bobs);
        OutSource = Bobs.Num() > 0 ? FString::Printf(L"the middle of %d Bob-faced shipping containers (tile %s)", Bobs.Num(), *Bobs[0]->Tile) : FString();
        return Bobs.Num() > 0;
    }
    // Captain Carp's truck: the container semi truck by the Cap'n Carp signs.
    if (Key.Equals(L"captaincarpstruck"))
    {
        const FTerrainActor* Truck = nullptr;
        float Nearest = 2000.0f;
        for (const FTerrainActor* Semi : TerrainActorsOf(Data, L"Car_SemiTruck_ContainerB_C"))
        {
            for (const FTerrainActor& Sign : Data.Terrain)
            {
                const float Distance = std::hypot(Sign.Location.X - Semi->Location.X, Sign.Location.Y - Semi->Location.Y);
                if (Distance < Nearest && Sign.ClassName.Contains(L"Carp_Sign", ESearchCase::CaseSensitive))
                {
                    Nearest = Distance;
                    Truck = Semi;
                }
            }
        }
        OutLocation = Truck ? Truck->Location : FVector();
        OutSource = Truck ? FString::Printf(L"the container semi truck %.0f from a Cap'n Carp sign (tile %s)", Nearest, *Truck->Tile) : FString();
        return Truck != nullptr;
    }
    // The boat launch: the boat dock plot the world settings give no location tags (the other one is Canoe Rentals').
    if (Key.Equals(L"boatlaunch"))
    {
        TArray<const FPlace*> Docks;
        for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
        {
            if (!Plot.bTagged && Plot.Name.Contains(L"BoatDock", ESearchCase::CaseSensitive))
            {
                Docks.Add(&Plot);
            }
        }
        OutLocation = Docks.Num() > 0 ? Docks[0]->Origin : FVector();
        OutSource = Docks.Num() > 0 ? FString::Printf(L"the boat dock plot without location tags (%s, %d of them)", *Docks[0]->Name, Docks.Num()) : FString();
        return Docks.Num() > 0;
    }
    // 13.00's High Hoops: the court with the extra tall basketball hoop, the only one of its class.
    if (Key.Equals(L"highhoop"))
    {
        for (const FActorClass& Class : Data.ActorClasses)
        {
            if (!Class.Name.Equals(L"B_BasketballHoopWithMinigame_TALL_C") || Class.Locations.Num() != 1)
            {
                continue;
            }
            const FVector& Hoop = Class.Locations[0];
            const FPlace* Court = nullptr;
            for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
            {
                const bool bHolds = Hoop.X > Plot.Box.Min.X && Hoop.X < Plot.Box.Max.X && Hoop.Y > Plot.Box.Min.Y && Hoop.Y < Plot.Box.Max.Y;
                if (bHolds && !IsTerrainTile(Data, Plot) && (!Court || Plot.Box.GetExtent().X * Plot.Box.GetExtent().Y < Court->Box.GetExtent().X * Court->Box.GetExtent().Y))
                {
                    Court = &Plot;
                }
            }
            OutLocation = Court ? Court->Origin : Hoop;
            OutSource = FString::Printf(L"the court of the tall basketball hoop (%s)", Court ? *Court->Name : L"no plot");
            return true;
        }
        return false;
    }
    // 13.40's Trophy: Thor's hammer. Its crater is a plot of its own (Apollo_POI_Crater_001, the calendar's TC1, off until then), at
    // the volume's own middle: the brush is centred and unscaled.
    if (Key.Equals(L"trophy"))
    {
        const TArray<FPlace> Craters = PlotsOnOrOff(Data.World, [](const TArray<FString>& LevelWords)
        {
            return LevelWords.Contains(FString(L"poi")) && LevelWords.Contains(FString(L"crater"));
        });
        if (Craters.Num() != 1)
        {
            return false;
        }
        OutLocation = Craters[0].Origin;
        OutSource = FString::Printf(L"the crater's plot (%s)", *Craters[0].Name);
        return true;
    }
    // 14.00's Doom's Domain. House Doom (DateHouse): the house with Doom's throne in it, whose level is named like any other
    // (Apollo_Sub_5x5_House_p). The middle of its plot, at half the height of its building actors.
    if (Key.Equals(L"datehouse"))
    {
        const FActorClass* const Throne = Data.ActorClasses.FindByPredicate([](const FActorClass& Class) { return Class.Name.Equals(L"Apollo_HighTower_DateThrone_C"); });
        const FPlot* const House = Throne && Throne->Levels.Num() == 1 ? Data.Plots.FindByPredicate([Throne](const FPlot& Plot) { return Plot.Level == Throne->Levels[0]; }) : nullptr;
        if (!House)
        {
            return false;
        }
        FBox Building;
        for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Data.World, ABuildingSMActor::StaticClass()))
        {
            if (Actor && Actor->GetOutermost()->GetFName() == House->Level)
            {
                Building += Actor->GetTransform().Translation;
            }
        }
        const FVector Middle = House->Place.Box.GetCenter();
        OutLocation = FVector(Middle.X, Middle.Y, Building.IsValid ? Building.GetCenter().Z : House->Place.Origin.Z);
        OutSource = FString::Printf(L"the house with Doom's throne (%s)", *House->Place.Name);
        return true;
    }
    // The Vault of Doom (DateRoom).
    if (Key.Equals(L"dateroom"))
    {
        const FBox Room = DoomsVault(Data);
        OutLocation = Room.IsValid ? Room.GetCenter() : FVector();
        OutSource = L"the vault behind Doom's keycard lock";
        return Room.IsValid;
    }
    // 14.10's Upstate New York (TomatoSphere): the round piece of land that came with Stark Industries, one mesh 37,771 to each side
    // of its middle, the volume 38,000.
    if (Key.Equals(L"tomatosphere"))
    {
        for (const FMeshActor& Land : MeshActorsOf(Data.World, L"SM_Apollo_SL_"))
        {
            if (Land.Box.GetExtent().X > 30000.0f && Land.Box.GetExtent().Y > 30000.0f)
            {
                OutLocation = Land.Box.GetCenter();
                OutSource = FString::Printf(L"the land that came with Stark Industries (%s)", *Land.Mesh);
                return true;
            }
        }
        return false;
    }
    // Its Stark Lake House (TomatoHouse): the house by the lake with a garden and a dock, plots of their own. The other two houses on
    // the lake have neither. The middle of the three, as wide as the volume leaves room for.
    if (Key.Equals(L"tomatohouse"))
    {
        const FPlace* Garden = nullptr;
        const FPlace* Dock = nullptr;
        const FPlace* House = nullptr;
        for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
        {
            Garden = ContainsSequence(PlotWords, { L"sl", L"garden" }) ? &Plot : Garden;
            Dock = ContainsSequence(PlotWords, { L"sl", L"dock" }) ? &Plot : Dock;
        }
        for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
        {
            if (Garden && Dock && ContainsSequence(PlotWords, { L"sl", L"house" })
                && (!House || (Plot.Origin - Garden->Origin).SizeSquared() < (House->Origin - Garden->Origin).SizeSquared()))
            {
                House = &Plot;
            }
        }
        if (!House)
        {
            return false;
        }
        FBox Grounds = House->Box;
        Grounds += Garden->Box;
        Grounds += Dock->Box;
        OutLocation = FVector(Grounds.GetCenter().X, Grounds.GetCenter().Y, House->Origin.Z);
        OutSource = FString::Printf(L"the lake house with its garden and dock (%s)", *House->Name);
        return true;
    }
    // Heroes' Park (a volume from 14.20 on): the park east of Weeping Woods, Apollo_Landmark_Park_001, on the map since 14.10. Its
    // things stand around the plot's origin, not in the middle of its streaming box.
    // Hey Boo Megastore (UnNamedPOI.Bshop, 14.30): the shop west of Holly Hedges, Apollo_POI_Superstore_001. Its volume is Holly
    // Hedges' brush at 0.38, half as wide as the plot (3854 by 3840). 14.20 has the unfinished shop there and no volume for it.
    // 14.40 made the volume anew, as UnNamedPOI.BooShop, for the same plot.
    const bool bMegastore = Key.Equals(L"bshop") || Key.Equals(L"booshop");
    if (bMegastore || Key.Equals(L"heroespark"))
    {
        const TArray<FPlace> Plots = PlotsOnOrOff(Data.World, [bMegastore](const TArray<FString>& LevelWords)
        {
            return LevelWords.Contains(FString(bMegastore ? L"poi" : L"landmark")) && LevelWords.Contains(FString(bMegastore ? L"superstore" : L"park"));
        });
        if (Plots.Num() != 1)
        {
            return false;
        }
        OutLocation = bMegastore ? FVector(Plots[0].Box.GetCenter().X, Plots[0].Box.GetCenter().Y, Plots[0].Origin.Z) : Plots[0].Origin;
        OutSource = FString::Printf(L"%s plot (%s)", bMegastore ? L"the megastore's" : L"the park's", *Plots[0].Name);
        return true;
    }
    // The Drop Shop (BoatSales): the shop on the bridge with the used-car signs, the only level that has them on 13.00 to 14.00.
    // Up to 13.40 its region of the discovery mask said so too (ResolveByName), and 14.00's volume has none.
    if (Key.Equals(L"boatsales"))
    {
        const FActorClass* const Signs = Data.ActorClasses.FindByPredicate([](const FActorClass& Class) { return Class.Name.Equals(L"Apollo_AlotOAuto_Sign_C"); });
        const bool bOneLevel = Signs && !Signs->Levels.ContainsByPredicate([Signs](const FName& Level) { return Level != Signs->Levels[0]; });
        const FPlot* const Shop = bOneLevel ? Data.Plots.FindByPredicate([Signs](const FPlot& Plot) { return Plot.Level == Signs->Levels[0]; }) : nullptr;
        OutLocation = Shop ? Shop->Place.Origin : FVector();
        OutSource = Shop ? FString::Printf(L"the plot with the used-car signs (%s)", *Shop->Place.Name) : FString();
        bOutPivot = Shop != nullptr;
        return Shop != nullptr;
    }
    // 13.00's Toilet Titan ("No. 2" on the map): the figure put together from bathroom fittings on the terrain, so of the
    // toilets there the one with the most kinds of them round it (tanks, urinals, sinks, a bathtub and a stall; the other
    // toilets are a lorry's load, all of one kind, and a single one).
    if (Key.Equals(L"toilettitan"))
    {
        constexpr float FigureReach = 1500.0f;
        int32_t MostKinds = 1;
        TArray<const FTerrainActor*> Fittings;
        for (const FTerrainActor& Toilet : Data.Terrain)
        {
            if (!Toilet.ClassName.Contains(L"Toilet", ESearchCase::CaseSensitive))
            {
                continue;
            }
            TArray<const FTerrainActor*> Near;
            TSet<FString> Kinds;
            for (const FTerrainActor& Other : Data.Terrain)
            {
                if (Other.ClassName.Contains(L"Bathroom", ESearchCase::CaseSensitive) && std::hypot(Other.Location.X - Toilet.Location.X, Other.Location.Y - Toilet.Location.Y) < FigureReach)
                {
                    Near.Add(&Other);
                    Kinds.Add(Other.ClassName);
                }
            }
            if (Kinds.Num() > MostKinds)
            {
                MostKinds = Kinds.Num();
                Fittings = MoveTemp(Near);
            }
        }
        OutLocation = MiddleOnLowest(Fittings);
        OutSource = Fittings.Num() > 0 ? FString::Printf(L"the middle of %d bathroom fittings of %d kinds (tile %s)", Fittings.Num(), MostKinds, *Fittings[0]->Tile) : FString();
        return Fittings.Num() > 0;
    }
    return false;
}

// Of matches that are the same place (one's centre inside the other), keeps the innermost.
static TArray<FPlace> Innermost(const TArray<FPlace>& Places)
{
    const auto Area = [](const FBox& Box) { return (Box.Max.X - Box.Min.X) * (Box.Max.Y - Box.Min.Y); };
    const auto ContainsXY = [](const FBox& Box, const FVector& Point) { return Point.X > Box.Min.X && Point.X < Box.Max.X && Point.Y > Box.Min.Y && Point.Y < Box.Max.Y; };
    TArray<FPlace> Result;
    for (int32_t Index = 0; Index < Places.Num(); ++Index)
    {
        const bool bHoldsAnother = Places.ContainsByPredicate([&](const FPlace& Other)
        {
            return &Other != &Places[Index] && Area(Other.Box) < Area(Places[Index].Box) && ContainsXY(Places[Index].Box, Other.Box.GetCenter());
        });
        if (!bHoldsAnother)
        {
            Result.Add(Places[Index]);
        }
    }
    return Result;
}

// What the warmup's player starts take up.
static FBox FindWarmupStarts(const FWorldData& Data)
{
    FBox Starts;
    for (const FActorClass& Class : Data.ActorClasses)
    {
        for (int32_t Index = 0; Class.Name.Equals(L"FortPlayerStartWarmup") && Index < Class.Locations.Num(); ++Index)
        {
            Starts += Class.Locations[Index];
        }
    }
    return Starts;
}

static void SortByPosition(TArray<FPlace>& Places)
{
    // Stable: places at the same position keep their order, as the std::sort this was (insertion sort at these counts) kept them.
    StableSort(Places.GetData(), Places.Num(), [](const FPlace& A, const FPlace& B)
    {
        const FVector CA = A.Box.GetCenter();
        const FVector CB = B.Box.GetCenter();
        return CA.X != CB.X ? CA.X < CB.X : CA.Y < CB.Y;
    });
}

// The arena cameras of one place, without the odd one far from the rest (a camera of Loot Lake's set looks at it from
// Tilted Towers): those within twice the median distance from the median point.
static TArray<FCamera> CameraCluster(const TArray<FCamera>& Cameras)
{
    if (Cameras.Num() < 3)
    {
        return Cameras;
    }
    const auto Median = [](TArray<float> Values)
    {
        Sort(Values.GetData(), Values.Num(), [](float A, float B) { return A < B; });
        return Values[Values.Num() / 2];
    };
    TArray<float> Xs;
    TArray<float> Ys;
    for (const FCamera& Camera : Cameras)
    {
        Xs.Add(Camera.Location.X);
        Ys.Add(Camera.Location.Y);
    }
    const float MX = Median(Xs);
    const float MY = Median(Ys);
    TArray<float> Distances;
    for (const FCamera& Camera : Cameras)
    {
        Distances.Add(std::hypot(Camera.Location.X - MX, Camera.Location.Y - MY));
    }
    const float Limit = Median(Distances) * 2.0f + 1.0f;
    TArray<FCamera> Kept;
    for (const FCamera& Camera : Cameras)
    {
        if (std::hypot(Camera.Location.X - MX, Camera.Location.Y - MY) <= Limit)
        {
            Kept.Add(Camera);
        }
    }
    return Kept;
}

// Whether a level's name holds the subject's words in order, each starting one of the name's words
// (Apollo_POI_Power_Plant for PowerPlant, Apollo_POI_MountainMeadows_001 for MountainMeadow).
static bool NamesSubject(const TArray<FString>& NameWords, const TArray<FString>& SubjectWords)
{
    for (int32_t Start = 0; SubjectWords.Num() > 0 && Start + SubjectWords.Num() <= NameWords.Num(); ++Start)
    {
        bool bMatches = true;
        for (int32_t Index = 0; Index < SubjectWords.Num() && bMatches; ++Index)
        {
            bMatches = NameWords[Start + Index].StartsWith(*SubjectWords[Index], ESearchCase::CaseSensitive);
        }
        if (bMatches)
        {
            return true;
        }
    }
    return false;
}

// Each place's group: the lowest index of the places joined to it.
static TArray<int32_t> GroupOfPlaces(const TArray<FPlace>& Places, float Margin)
{
    TArray<int32_t> Group;
    for (int32_t Index = 0; Index < Places.Num(); ++Index)
    {
        Group.Add(Index);
    }
    const auto Near = [Margin](const FBox& A, const FBox& B)
    {
        return A.Min.X - Margin <= B.Max.X && B.Min.X - Margin <= A.Max.X && A.Min.Y - Margin <= B.Max.Y && B.Min.Y - Margin <= A.Max.Y;
    };
    for (bool bMerged = true; bMerged;)
    {
        bMerged = false;
        for (int32_t A = 0; A < Places.Num(); ++A)
        {
            for (int32_t B = A + 1; B < Places.Num(); ++B)
            {
                if (Group[A] != Group[B] && Near(Places[A].Box, Places[B].Box))
                {
                    const int32_t Low = FMath::Min(Group[A], Group[B]);
                    const int32_t High = FMath::Max(Group[A], Group[B]);
                    for (int32_t& Member : Group)
                    {
                        Member = Member == High ? Low : Member;
                    }
                    bMerged = true;
                }
            }
        }
    }
    return Group;
}

// How many separate groups the places make: places whose boxes come within Margin of each other are one group.
static int32_t CountPlaceGroups(const TArray<FPlace>& Places, float Margin)
{
    const TArray<int32_t> Group = GroupOfPlaces(Places, Margin);
    int32_t Groups = 0;
    for (int32_t Index = 0; Index < Places.Num(); ++Index)
    {
        Groups += Group[Index] == Index ? 1 : 0;
    }
    return Groups;
}

// The groups themselves, each in the order of its first place.
static TArray<TArray<FPlace>> GroupPlaces(const TArray<FPlace>& Places, float Margin)
{
    const TArray<int32_t> Group = GroupOfPlaces(Places, Margin);
    TArray<TArray<FPlace>> Groups;
    TMap<int32_t, int32_t> Slots;
    for (int32_t Index = 0; Index < Places.Num(); ++Index)
    {
        const int32_t* Slot = Slots.Find(Group[Index]);
        const int32_t At = Slot ? *Slot : Groups.Num();
        if (!Slot)
        {
            Slots.Add(Group[Index], At);
            Groups.AddDefaulted();
        }
        Groups[At].Add(Places[Index]);
    }
    return Groups;
}

static FString Describe(const FVector& V)
{
    return FString::Printf(L"(%.0f, %.0f, %.0f)", V.X, V.Y, V.Z);
}

static bool HasTagUnder(const AFortPoiVolume* Volume, const wchar_t* Parent)
{
    return Volume->LocationTags.GameplayTags.ContainsByPredicate([Parent](const FGameplayTag& Tag) { return Tag.TagName.ToString().StartsWith(Parent, ESearchCase::CaseSensitive); });
}

// Whether a plot is a tile of the island's terrain, not a place on it: <persistent map>_Sub_A1 (Season 11), Sublevel_X0Y0
// (the maps before it).
static bool IsTerrainTile(const FWorldData& Data, const FPlace& Place)
{
    return Place.Name.StartsWith(L"Sublevel_X", ESearchCase::CaseSensitive) || Place.Name.StartsWith(*TerrainTilePrefix(Data.World), ESearchCase::CaseSensitive);
}

// The plots the world settings tag with the volume's location tags.
static void AddTaggedPlots(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
    {
        if (const TArray<FPlace>* Plots = Data.TaggedPlots.Find(Tag.TagName))
        {
            // With plots of two tags, neither tag's plots say where the volume ends (FitToPlots).
            Resolved.PlotTag = Resolved.Places.Num() == 0 ? Tag.TagName : FName();
            Resolved.Places.Append(*Plots);
            Resolved.Source += FString::Printf(L"%sthe plots the world settings tag %s", Resolved.Source.IsEmpty() ? L"" : L" and ", *Tag.TagName.ToString());
        }
    }
    Resolved.bFromMapData = Resolved.Places.Num() > 0;
    Resolved.Kind = Resolved.bFromMapData ? L"plot tags" : Resolved.Kind;
}

// The spread of the arena cameras named for a volume, without the odd one out. Returns the first one's name.
static FString FindCameras(const AFortPoiVolume* Volume, const TArray<FString>& SubjectWords, const FWorldData& Data, FBox& OutSpread, FString& OutSource)
{
    TArray<FCamera> Named;
    for (const FCamera& Camera : Data.Cameras)
    {
        const bool bZone = !Camera.Zone.IsNone()
            && Volume->LocationTags.GameplayTags.ContainsByPredicate([&Camera](const FGameplayTag& Tag) { return Tag.TagName == Camera.Zone; });
        if (bZone || ContainsSequence(Words(Camera.Name), SubjectWords))
        {
            Named.Add(Camera);
        }
    }
    if (Named.Num() == 0)
    {
        return FString();
    }
    const TArray<FCamera> Cluster = CameraCluster(Named);
    for (const FCamera& Camera : Cluster)
    {
        OutSpread += Camera.Location;
    }
    OutSource = FString::Printf(L"%d of %d arena cameras (%s)", Cluster.Num(), Named.Num(), *Data.CameraSource);
    return Cluster[0].Name;
}

// The name the map shows for the volume (its UFortPoi_DiscoverableComponent's PlayerFacingName), empty without one.
static FString PlayerFacingNameOf(const AFortPoiVolume* Volume)
{
    if (!UFortPoi_DiscoverableComponent::IsAvailable() || !UFortPoi_DiscoverableComponent::HasPlayerFacingName())
    {
        return FString();
    }
    for (UActorComponent* Component : Volume->GetComponentsByClass(UFortPoi_DiscoverableComponent::StaticClass()))
    {
        const FText Name = Component ? static_cast<UFortPoi_DiscoverableComponent*>(Component)->PlayerFacingName : FText();
        return Name.HasTextData() ? UKismetTextLibrary::Conv_TextToString(Name) : FString();
    }
    return FString();
}

// Season 11 on: the places the challenge map marks for location tags, from the build's quest indicator data (the
// UFortQuestIndicatorData the game data holds: /Game/Quests/QuestIndicatorData on 12.61 and 13.00). Epic's quest markers
// read them (UFortQuestIndicatorData::GetLocationsForQuest, 13.00 0x...CAEBC6E0); here they say where a shapeless volume
// with that tag stands. Against 12.61's server-asset volumes, 97 of the 99 table rows whose tag has a volume lie inside
// it and all 19 ChallengeMapPoiData entries do; 13.00's give 91 of its 130 volumes a place.
// Two kinds of point, by the same comparison: the rows of landmarks and quest volumes are the volume actor's own location
// (some 70 checked, all but one exactly), so the brush lies round it by its own origin (up to 48 m from its middle: Canoe Rentals). The named
// places' rows (Athena.Location.POI.*) and 12.x's map entries are markers near the volume's middle. From 13.00, where the
// map entries have calendar events, those too are the actors' locations (the ten named places 13.00 didn't touch have
// 12.61's exactly).
static void GatherQuestIndicatorData(FWorldData& Data)
{
    if (!UFortQuestIndicatorData::IsAvailable())
    {
        Data.QuestSource = L"no UFortQuestIndicatorData in this build";
        return;
    }
    // Kept for a run for one level: the walk over the match's objects takes some 45 ms.
    static TArray<FWeakObjectPtr> Known;
    if (!Data.OnlyLevel || !Known.ContainsByPredicate([](const FWeakObjectPtr& Indicators) { return Indicators.Get() != nullptr; }))
    {
        Known.Empty();
        for (TObjectIterator<UFortQuestIndicatorData> It; It; ++It)
        {
            Known.Add(FWeakObjectPtr(reinterpret_cast<UObject*>(*It)));
        }
    }
    for (const FWeakObjectPtr& Weak : Known)
    {
        UFortQuestIndicatorData* const Indicators = reinterpret_cast<UFortQuestIndicatorData*>(Weak.Get());
        if (!Indicators)
        {
            continue;
        }
        const int32_t Before = Data.QuestLocations.Num();
        TStructArray<FFortChallengeMapPoiData>& MapPois = Indicators->ChallengeMapPoiData;
        for (int32_t Index = 0; Index < MapPois.Num(); ++Index)
        {
            const FFortChallengeMapPoiData& Entry = MapPois[Index];
            const FName Tag = static_cast<FGameplayTag>(Entry.LocationTag).TagName;
            if (Tag.IsNone())
            {
                continue;
            }
            const FText Text = Entry.Text;
            Data.QuestLocations.Add({ Tag, Entry.WorldLocation, Text.HasTextData() ? UKismetTextLibrary::Conv_TextToString(Text) : FString(), Entry.CalendarEventsRequired, true,
                FFortChallengeMapPoiData::HasCalendarEventsRequired() });
        }
        const int32_t MapEntries = Data.QuestLocations.Num() - Before;
        UDataTable* Table = UFortQuestIndicatorData::HasQuestTagToLocationDataTable() ? static_cast<UDataTable*>(Indicators->QuestTagToLocationDataTable) : nullptr;
        if (Table && static_cast<UScriptStruct*>(Table->RowStruct) == FFortQuestTagToLocationDataRow::StaticStruct())
        {
            for (const TPair<FName, uint8_t*>& Row : Table->GetRowMap())
            {
                if (Row.Value)
                {
                    const bool bPivot = !Row.Key.ToString().StartsWith(L"Athena.Location.POI.", ESearchCase::IgnoreCase);
                    Data.QuestLocations.Add({ Row.Key, reinterpret_cast<const FFortQuestTagToLocationDataRow*>(Row.Value)->WorldLocation, FString(), {}, false, bPivot });
                }
            }
        }
        Data.QuestSource += FString::Printf(L"%s%s: %d challenge map entries, %d table rows", Data.QuestSource.IsEmpty() ? L"" : L"; ", *Indicators->GetName(), MapEntries,
            Data.QuestLocations.Num() - Before - MapEntries);
    }
    if (Data.QuestSource.IsEmpty())
    {
        Data.QuestSource = L"no quest indicator data loaded";
    }
}

static bool SameEvents(const TArray<FString>& A, const TArray<FString>& B)
{
    return A.Num() == B.Num() && !A.ContainsByPredicate([&B](const FString& Event) { return !B.Contains(Event); });
}

// Where the quest indicator data marks the volume's place (GatherQuestIndicatorData), in this order:
// 1. a challenge map entry for one of its tags that holds during the same calendar events (13.00's Fortilla and Rickety
//    Rig volumes, one per range of water levels, each find their own; before 13.00 neither side has events);
// 2. the table's row for one of its tags;
// 3. a challenge map entry for one of its tags, the first that shares an event with it;
// 4. the table's row for the quest place it is the landmark of: 14.10 split 14.00's awakening places in two volumes with the same
//    middle, Athena.Location.Quest.Awake.MountainRuin and Athena.Location.UnNamedPOI.Awake.Ruins, and has a row for the first only.
//    The second volume's own name still says which (FortPoiVolume_Unnamed_MountainRuin). 14.40's witch shacks are such pairs too,
//    the quest's with the number in one word and Epic's spelling: UnNamedPOI.witchshack.01 and unnamedlpoi.witchshack01;
// 5. a challenge map entry named as the volume's map name (13.00's Flooded* volumes: UnNamedPOI.FloodedDirtyDocks is
//    "Dirty Docks", whose entry is POI.DirtyDocks), one that shares an event with it first, then one that always holds.
static bool FindQuestIndicatorLocation(const AFortPoiVolume* Volume, const FWorldData& Data, FVector& OutLocation, bool& bOutPivot, FString& OutSource)
{
    if (Data.QuestLocations.Num() == 0)
    {
        return false;
    }
    const TArray<FString> Events = Volume->EventsEnabledDuring;
    const auto Shares = [&Events](const FQuestLocation& Place)
    {
        return Place.Events.ContainsByPredicate([&Events](const FString& Event) { return Events.Contains(Event); });
    };
    // 15.00's nine Bigfoot volumes share a tag, and the table has nine entries with it: each volume takes one, by its name's turn.
    int32_t Turn = 0;
    if (Packed::Changelist() >= Season15Changelist && Volume->LocationTags.Num() > 0)
    {
        const TArray<const AFortPoiVolume*>* const Same = Data.SameTag.Find(Volume->LocationTags.GameplayTags[0].TagName);
        Turn = Same ? FMath::Max(Same->Find(Volume), 0) : 0;
    }
    const auto Pick = [&Data, Turn](const auto& Matches) -> const FQuestLocation*
    {
        const FQuestLocation* Last = nullptr;
        int32_t Left = Turn;
        for (const FQuestLocation& Place : Data.QuestLocations)
        {
            if (Matches(Place))
            {
                Last = &Place;
                if (Left-- == 0)
                {
                    break;
                }
            }
        }
        return Last;
    };
    const FQuestLocation* Found = nullptr;
    const wchar_t* How = L"";
    for (int32_t Step = 0; Step < 3 && !Found; ++Step)
    {
        for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
        {
            const FName TagName = Tag.TagName;
            Found = Step == 0 ? Pick([&](const FQuestLocation& Place) { return Place.bMapEntry && Place.Tag == TagName && SameEvents(Place.Events, Events); })
                  : Step == 1 ? Pick([&](const FQuestLocation& Place) { return !Place.bMapEntry && Place.Tag == TagName; })
                              : Pick([&](const FQuestLocation& Place) { return Place.bMapEntry && Place.Tag == TagName && (Shares(Place) || Place.Events.Num() == 0 || Events.Num() == 0); });
            if (Found)
            {
                How = Step == 1 ? L"its tag's row of the quest location table" : L"the challenge map's entry for its tag";
                break;
            }
        }
    }
    for (int32_t Index = 0; !Found && Index < Volume->LocationTags.GameplayTags.Num(); ++Index)
    {
        const TArray<FString> Segments = TagSegments(Volume->LocationTags.GameplayTags[Index].TagName.ToString());
        if (Segments.Num() == 5 && Segments[0] == L"Athena" && Segments[1] == L"Location" && Segments[2].Equals(L"UnNamedPOI", ESearchCase::IgnoreCase))
        {
            const FName QuestTag(*FString::Printf(L"Athena.Location.Quest.%s.%s", *Segments[3], *NamedPlaceOf(Volume)));
            const FName NumberedTag(*FString::Printf(L"Athena.Location.UnnamedLPOI.%s%s", *Segments[3], *Segments[4]));
            Found = Pick([&](const FQuestLocation& Place) { return !Place.bMapEntry && (Place.Tag == QuestTag || Place.Tag == NumberedTag); });
            How = L"the quest location table's row of the quest place it is the landmark of";
        }
    }
    // 16.00 turned Grumpy Greens to stone: its volume is RockFace's ("Grumpy Gravel"), and the map's entry is still BushFace's.
    if (!Found && Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(L"Athena.Location.UnNamedPOI.RockFace"))))
    {
        static const FName BushFace(L"Athena.Location.UnnamedPOI.BushFace");
        Found = Pick([](const FQuestLocation& Place) { return Place.bMapEntry && Place.Tag == BushFace; });
        How = L"the challenge map's entry for the place it was";
    }
    // Not a character's volume: 16.00's round Ragnarok, 80 m off the ship, has the ship's map name (Viking Vessel).
    const bool bCharacters = Packed::Changelist() >= Season16Changelist && (HasTagUnder(Volume, L"Athena.Location.POI.Tandem.") || HasTagUnder(Volume, L"Athena.Location.UnNamedPOI.Tandem."));
    const FString FacingName = Found || bCharacters ? FString() : PlayerFacingNameOf(Volume);
    if (!FacingName.IsEmpty())
    {
        const auto Named = [&FacingName](const FQuestLocation& Place) { return Place.bMapEntry && Place.Text.Equals(FacingName, ESearchCase::IgnoreCase); };
        Found = Pick([&](const FQuestLocation& Place) { return Named(Place) && Shares(Place); });
        Found = Found ? Found : Pick([&](const FQuestLocation& Place) { return Named(Place) && Place.Events.Num() == 0; });
        Found = Found ? Found : Pick(Named);
        How = L"the challenge map's entry for its map name";
    }
    if (!Found)
    {
        return false;
    }
    OutLocation = Found->Location;
    bOutPivot = Found->bPivot;
    FString EventList;
    for (const FString& Event : Found->Events)
    {
        EventList += (EventList.IsEmpty() ? L" during " : L", ") + Event;
    }
    OutSource = FString::Printf(L"%s (%s%s%s)", How, *Found->Tag.ToString(), Found->Text.IsEmpty() ? L"" : *(L" \"" + Found->Text + L"\""), *EventList);
    return true;
}

// The middle of a region of the discovery mask, on the median height of the terrain actors in it. False when the region
// is empty or there is no mask.
static bool FindRegionMiddle(const FWorldData& Data, int32_t BitId, FVector& OutLocation, int64_t& OutPixels)
{
    const FDiscoveryMask& Mask = Data.Mask;
    double SumX = 0.0;
    double SumY = 0.0;
    OutPixels = 0;
    for (int32_t Y = 0; Mask.Pixels && BitId > 0 && Y < Mask.SizeY; ++Y)
    {
        for (int32_t X = 0; X < Mask.SizeX; ++X)
        {
            if (Mask.Pixels[Y * Mask.SizeX + X] == BitId)
            {
                SumX += X + 0.5;
                SumY += Y + 0.5;
                ++OutPixels;
            }
        }
    }
    if (OutPixels == 0)
    {
        return false;
    }
    OutLocation = Mask.PixelToWorld(static_cast<float>(SumX / OutPixels), static_cast<float>(SumY / OutPixels));
    TArray<const FTerrainActor*> Inside;
    for (const FTerrainActor& Terrain : Data.Terrain)
    {
        if (Mask.IsInRegion(Terrain.Location, BitId))
        {
            Inside.Add(&Terrain);
        }
    }
    OutLocation.Z = MedianZ(Inside);
    return true;
}

// A source's name words ("the" dropped: The Agency, The Orchard), and whether they say enough to name a place by: two
// words, or one of four letters or more.
static TArray<FString> NameWords(const FString& Name)
{
    TArray<FString> Result = Words(Name);
    Result.RemoveAll([](const FString& Word) { return Word == L"the"; });
    return Result;
}

static bool SaysEnough(const TArray<FString>& NameWords)
{
    return NameWords.Num() > 1 || (NameWords.Num() == 1 && NameWords[0].Len() >= 4 && !IsNumber(NameWords[0]));
}

static FVector CentreOf(const TArray<FPlace>& Places)
{
    FBox Box;
    for (const FPlace& Place : Places)
    {
        Box += Place.Box;
    }
    return Box.GetCenter();
}

// Season 11 on, for a volume no plot tag, landmark or camera places: the sources that name it, in order (see the top of
// this file). Each source's places are kept to the volume's region of the discovery mask when it has one and the mask
// is read, plots are reduced to the innermost, and the places are grouped (within the volume's brush for plots, its own
// size for actors). An unnumbered volume takes the first source that gives one group; a numbered one the first that
// gives as many groups as its set has volumes (or one class of actors that does), the n-th of them by position.
static bool ResolveByName(const AFortPoiVolume* Volume, const FSubject& Subject, const TArray<FString>& SubjectWords, const FWorldData& Data, float PlotMargin, float OwnMargin,
    FResolved& Resolved, FString& Reason)
{
    // A source gives no more places than this (a word on hundreds of props names none of them).
    constexpr int32_t MaxPlaces = 512;
    const bool bBiome = HasTagUnder(Volume, L"Athena.Location.Biome.");
    const int32_t BitId = DiscoverMinimapBitIdOf(Volume);
    const bool bRegion = BitId > 0 && Data.Mask.Pixels;
    const FString FacingName = PlayerFacingNameOf(Volume);
    const TArray<FString> FacingWords = NameWords(FacingName);
    const FFamily* Family = !Subject.Family.IsEmpty() ? Data.Families.Find(Subject.Family) : nullptr;
    const int32_t SetSize = Family ? Family->Numbers.Num() : 0;
    const int32_t Rank = Family ? Family->Numbers.Find(Subject.Number) : -1;
    const float Margin = Family ? FMath::Max(Family->Margin, OwnMargin) : OwnMargin;
    const FString Key = Subject.Name.ToLower();
    const bool bNoSwimming = Data.HasQuestLocations() && Key.Equals(L"noswimming");

    const auto Pattern = [](const TArray<FString>& Words)
    {
        FString Result;
        for (const FString& Word : Words)
        {
            Result += (Result.IsEmpty() ? L"" : L"*") + Word;
        }
        return Result;
    };
    // Plots named by the words: all of them in order, or the one word.
    const auto Plots = [&Data, &Key](const TArray<FString>& Words, bool bFree)
    {
        TArray<FPlace> Found;
        for (int32_t Index = 0; Index < Data.Plots.Num(); ++Index)
        {
            const FPlot& Plot = Data.Plots[Index];
            const bool bNamed = Words.Num() > 1 ? NamesSubject(Plot.Words, Words) : Plot.Words.Contains(Words[0]);
            const bool bTaken = bFree && Index < Data.PlotNamedBy.Num()
                && Data.PlotNamedBy[Index].ContainsByPredicate([&Key](const FString& Other) { return Other != Key; });
            if (bNamed && !bTaken && !IsTerrainTile(Data, Plot.Place))
            {
                Found.Add(Plot.Place);
            }
        }
        return Found;
    };
    // The actors of the classes whose names hold the words (each starting a word of the name), or the one word exactly.
    const auto Actors = [&Data](const TArray<FString>& Words, bool bExact)
    {
        TArray<FPlace> Found;
        for (const FActorClass& Class : Data.ActorClasses)
        {
            if (bExact ? Class.Words.Contains(Words[0]) : NamesSubject(Class.Words, Words))
            {
                for (int32_t Index = 0; Index < Class.Locations.Num(); ++Index)
                {
                    FPlace Place{ Class.Name, FBox(Class.Locations[Index], Class.Locations[Index]), Class.Locations[Index] };
                    Place.Yaw = Class.Yaws[Index];
                    Place.Level = Class.Levels[Index];
                    Found.Add(Place);
                }
            }
        }
        return Found;
    };

    struct FSource
    {
        FString Name;
        TArray<FPlace> Places;
        bool bActors = false;
    };
    TArray<FSource> Sources;
    const auto Add = [&Sources](FString Name, TArray<FPlace> Places, bool bActors)
    {
        if (Places.Num() > 0)
        {
            Sources.Add({ MoveTemp(Name), MoveTemp(Places), bActors });
        }
    };
    const bool bSeveral = SubjectWords.Num() > 1;
    if (bSeveral)
    {
        Add(FString::Printf(L"plots of levels named *%s*", *Pattern(SubjectWords)), Plots(SubjectWords, false), false);
    }
    if (SaysEnough(FacingWords))
    {
        Add(FString::Printf(L"plots of levels named for its name \"%s\"", *FacingName), Plots(FacingWords, false), false);
    }
    if (!bBiome && SaysEnough(SubjectWords))
    {
        Add(FString::Printf(L"actors of classes named *%s*", *Pattern(SubjectWords)), Actors(SubjectWords, false), true);
    }
    if (!bBiome && SaysEnough(FacingWords))
    {
        Add(FString::Printf(L"actors of classes named for its name \"%s\"", *FacingName), Actors(FacingWords, false), true);
    }
    // A first word of one or two letters isn't a name (NoSweat's "no" for NoFishing and NoSwimming).
    if (!bSeveral || SubjectWords[0].Len() >= 3)
    {
        Add(FString::Printf(L"plots of levels named *%s*", *SubjectWords[0]), Plots({ SubjectWords[0] }, true), false);
    }
    // Its last word only within its region (Camp Cod's Apollo_*_Camp_*, Hilltop House's *House*).
    const FString& Last = SubjectWords[SubjectWords.Num() - 1];
    if (bSeveral && bRegion && Last.Len() >= 4)
    {
        Add(FString::Printf(L"plots of levels named *%s*", *Last), Plots({ Last }, true), false);
        if (!bBiome)
        {
            Add(FString::Printf(L"actors of classes named *%s*", *Last), Actors({ Last }, true), true);
        }
    }

    FString Tried;
    for (FSource& Source : Sources)
    {
        TArray<FPlace> Places = MoveTemp(Source.Places);
        if (bRegion)
        {
            const int32_t Before = Places.Num();
            Places.RemoveAll([&Data, BitId](const FPlace& Place) { return !Data.Mask.IsInRegion(Place.Origin, BitId); });
            if (Places.Num() == 0)
            {
                Tried += FString::Printf(L"; %s: none in its discovery region %d", *Source.Name, BitId);
                continue;
            }
            Source.Name += Places.Num() < Before ? FString::Printf(L" in its discovery region %d", BitId) : FString();
        }
        if (Places.Num() > MaxPlaces)
        {
            Tried += FString::Printf(L"; %s: %d places", *Source.Name, Places.Num());
            continue;
        }
        if (!Source.bActors && !Family && bRegion && !bBiome && Data.HasQuestLocations())
        {
            // The whole place's own plot, not a building in it (13.00's Yacht: Apollo_POI_Yacht_003, not its
            // Apollo_7x12_Yacht_Residential_a). The volume's actor stands about where that plot does: 13.20's quest location
            // table has The Yacht's 240 from it.
            const FPlace* Poi = nullptr;
            int32_t PoiPlots = 0;
            for (const FPlace& Place : Places)
            {
                if (Words(Place.Name).Contains(FString(L"poi")))
                {
                    Poi = &Place;
                    ++PoiPlots;
                }
            }
            if (PoiPlots == 1)
            {
                Resolved.Places.Add({ Poi->Name, FBox(Poi->Origin, Poi->Origin), Poi->Origin });
                Resolved.Source = FString::Printf(L"the POI plot of %s at %s", *Source.Name, *Describe(Poi->Origin));
                Resolved.bFromLandmark = true;
                Resolved.bPivot = true;
                Resolved.Kind = L"level names";
                return true;
            }
        }
        if (!Source.bActors)
        {
            Places = Innermost(Places);
        }
        TArray<TArray<FPlace>> Groups = GroupPlaces(Places, Source.bActors ? Margin : PlotMargin);
        // The signs members told apart by height have (FindEndOfPlace) are taken.
        for (int32_t End = 0; Family && End < Family->EndPlaces.Num(); ++End)
        {
            const TArray<FBox>* Boxes = Data.PlacedPlaces.Find(Family->EndPlaces[End]);
            Groups.RemoveAll([Boxes](const TArray<FPlace>& Group)
            {
                const FVector Middle = CentreOf(Group);
                return Boxes && Boxes->ContainsByPredicate([&Middle](const FBox& Box) { return Middle.X > Box.Min.X && Middle.X < Box.Max.X && Middle.Y > Box.Min.Y && Middle.Y < Box.Max.Y; });
            });
        }
        if (bNoSwimming && Source.bActors && Groups.Num() > SetSize)
        {
            // Eleven signs for Epic's nine volumes (12.61 to 13.20). The two without one stand in Season 12's hideouts, on The
            // Yacht and in the teddy bears' base under Weeping Woods, where nobody swims.
            Groups.RemoveAll([](const TArray<FPlace>& Group)
            {
                const TArray<FString> LevelWords = Words(Group[0].Level.ToString());
                return LevelWords.Contains(FString(L"yacht")) || (LevelWords.Contains(FString(L"teddy")) && LevelWords.Contains(FString(L"base")));
            });
        }
        const auto LeaveKnown = [Family, SetSize, Margin](TArray<TArray<FPlace>>& Things)
        {
            for (int32_t Index = 0; Family && Index < Family->Known.Num() && Things.Num() > SetSize; ++Index)
            {
                const FVector& Known = Family->Known[Index];
                int32_t Nearest = -1;
                float NearestDistance = Margin * 2.0f;
                for (int32_t Thing = 0; Thing < Things.Num(); ++Thing)
                {
                    const FVector Middle = CentreOf(Things[Thing]);
                    const float Distance = std::hypot(Middle.X - Known.X, Middle.Y - Known.Y);
                    if (Distance < NearestDistance)
                    {
                        Nearest = Thing;
                        NearestDistance = Distance;
                    }
                }
                if (Nearest >= 0)
                {
                    Things.RemoveAt(Nearest);
                }
            }
        };
        LeaveKnown(Groups);
        if (Family && Groups.Num() != SetSize && Source.bActors)
        {
            // Of several classes, one may have one actor at each (Agency_Hatch_Base_C beside the hatch doors).
            TMap<FString, TArray<FPlace>> ByClass;
            for (const FPlace& Place : Places)
            {
                ByClass.FindOrAdd(Place.Name).Add(Place);
            }
            for (const TPair<FString, TArray<FPlace>>& Class : ByClass)
            {
                TArray<TArray<FPlace>> ClassGroups = GroupPlaces(Class.Value, Margin);
                LeaveKnown(ClassGroups);
                if (ClassGroups.Num() == SetSize)
                {
                    Groups = MoveTemp(ClassGroups);
                    Source.Name += FString::Printf(L" (%s)", *Class.Key);
                    break;
                }
            }
        }
        if (Family ? Groups.Num() != SetSize || Rank < 0 : Groups.Num() != 1)
        {
            Tried += Family ? FString::Printf(L"; %s: %d places for the %d of its set", *Source.Name, Groups.Num(), SetSize)
                            : FString::Printf(L"; %s: %d places apart", *Source.Name, Groups.Num());
            continue;
        }
        if (Family)
        {
            StableSort(Groups.GetData(), Groups.Num(), [](const TArray<FPlace>& A, const TArray<FPlace>& B)
            {
                const FVector CA = CentreOf(A);
                const FVector CB = CentreOf(B);
                return CA.X != CB.X ? CA.X < CB.X : CA.Y < CB.Y;
            });
            Source.Name += FString::Printf(L", no. %d of %d by position", Rank + 1, SetSize);
        }
        int32_t Picked = Family ? Rank : 0;
        if (Family && !Source.bActors && Data.HasQuestLocations())
        {
            // Plots numbered as the set is (13.20's SandRocks.01 to .03: Apollo_1x1_SandCastle_Island_01 to _03).
            TArray<int32_t> Numbered;
            for (int32_t Index = 0; Index < Groups.Num(); ++Index)
            {
                const TArray<FString> LevelWords = Words(Groups[Index][0].Name);
                const bool bNumber = LevelWords.ContainsByPredicate([&Subject](const FString& Word) { return Word.Len() > 1 && IsNumber(Word) && FCString::Atoi(*Word) == Subject.Number; });
                if (bNumber)
                {
                    Numbered.Add(Index);
                }
            }
            if (Numbered.Num() == 1)
            {
                Picked = Numbered[0];
                Source.Name += FString::Printf(L" (its level's own number %d)", Subject.Number);
            }
        }
        const TArray<FPlace>& Chosen = Groups[Picked];
        Resolved.Source = Source.Name;
        if (!Source.bActors)
        {
            Resolved.Places = Chosen;
            Resolved.Kind = Source.Name.Contains(L"its name \"", ESearchCase::CaseSensitive) ? L"its map name" : L"level names";
            return true;
        }
        // Actors are points: the volume stands over their middle (medians), on the lowest, as over a landmark.
        TArray<float> Xs;
        TArray<float> Ys;
        float Lowest = Chosen[0].Origin.Z;
        for (const FPlace& Place : Chosen)
        {
            Xs.Add(Place.Origin.X);
            Ys.Add(Place.Origin.Y);
            Lowest = FMath::Min(Lowest, Place.Origin.Z);
        }
        Sort(Xs.GetData(), Xs.Num(), [](float A, float B) { return A < B; });
        Sort(Ys.GetData(), Ys.Num(), [](float A, float B) { return A < B; });
        FVector Middle(Xs[Xs.Num() / 2], Ys[Ys.Num() / 2], Lowest);
        if (bNoSwimming)
        {
            // Over the water the sign warns of, on its right (-Y) for seven of the nine: 12.61's own volumes lie 170 to 2,580 that
            // way. Half the volume's own half size keeps the sign inside.
            Middle = Middle + TurnedBy(FVector(0.0f, -OwnMargin * 0.5f, 0.0f), Chosen[0].Yaw);
        }
        Resolved.Places.Add({ Chosen[0].Name, FBox(Middle, Middle), Middle });
        Resolved.Source = FString::Printf(L"%s (%d of %s) at %s", *Source.Name, Chosen.Num(), *Chosen[0].Name, *Describe(Middle));
        Resolved.bFromLandmark = true;
        Resolved.Kind = L"actor classes";
        return true;
    }

    if (!Family && bRegion && !bBiome && Data.HasQuestLocations())
    {
        // Plots in its region that name it between them (13.00's RestaurantGas: Apollo_5x5_Restaurant_a and
        // Apollo_3x3_GasStation_c side by side).
        TArray<FPlace> Between;
        int32_t Named = 0;
        for (const FString& Word : SubjectWords)
        {
            const int32_t Before = Between.Num();
            for (const FPlace& Place : Word.Len() >= 3 ? Plots({ Word }, true) : TArray<FPlace>())
            {
                if (Data.Mask.IsInRegion(Place.Origin, BitId))
                {
                    Between.Add(Place);
                }
            }
            Named += Between.Num() > Before ? 1 : 0;
        }
        if (bSeveral && Named == SubjectWords.Num() && Between.Num() == Named && CountPlaceGroups(Between, PlotMargin) == 1)
        {
            const FVector Side = CentreOf(Between);
            const FVector Stand(Side.X, Side.Y, Between[0].Origin.Z);
            Resolved.Places.Add({ Between[0].Name + L" + " + Between[Between.Num() - 1].Name, FBox(Stand, Stand), Stand });
            Resolved.Source = FString::Printf(L"the middle of the %d plots in its discovery region %d that name it at %s", Between.Num(), BitId, *Describe(Stand));
            Resolved.bFromLandmark = true;
            Resolved.Kind = L"level names";
            return true;
        }
        // The one place built in its region: the only plot there of a level named *POI* (13.00's Sharky Shell on
        // Apollo_POI_SJI_001_c, Brutus' Basin on Apollo_POI_MountainHead_002, the Drop Shop on Apollo_POI_Bridge_006_c). Its
        // volume's actor stands about where the plot does, as the other landmarks' do.
        const FPlace* Only = nullptr;
        int32_t PoiPlots = 0;
        for (const FPlot& Plot : Data.Plots)
        {
            if (Plot.Words.Contains(FString(L"poi")) && !IsTerrainTile(Data, Plot.Place) && Data.Mask.IsInRegion(Plot.Place.Origin, BitId))
            {
                Only = &Plot.Place;
                ++PoiPlots;
            }
        }
        if (PoiPlots == 1)
        {
            Resolved.Places.Add({ Only->Name, FBox(Only->Origin, Only->Origin), Only->Origin });
            Resolved.Source = FString::Printf(L"the only POI plot in its discovery region %d at %s", BitId, *Describe(Only->Origin));
            Resolved.bFromLandmark = true;
            Resolved.bPivot = true;
            Resolved.Kind = L"level names";
            return true;
        }
    }
    if (bBiome && Data.HasQuestLocations() && Key.Equals(L"starterisland"))
    {
        // Where the warmup's player starts are (12.61's own is 1,700 from their middle, 42,000 across).
        const FBox Starts = FindWarmupStarts(Data);
        if (Starts.IsValid)
        {
            const FVector Stand(Starts.GetCenter().X, Starts.GetCenter().Y, Starts.Min.Z);
            Resolved.Places.Add({ L"FortPlayerStartWarmup", FBox(Stand, Stand), Stand });
            Resolved.Source = FString::Printf(L"the middle of the warmup's player starts at %s", *Describe(Stand));
            Resolved.bFromLandmark = true;
            Resolved.Kind = L"actor classes";
            return true;
        }
    }
    if (bBiome && Data.HasQuestLocations() && Key.Len() >= 8 && Key.EndsWith(L"land", ESearchCase::CaseSensitive))
    {
        // Farmland, round the farm: the largest placed location whose name ends in its first word (Frenzy Farm, not 13.00's
        // Fish Farm barge; 12.61's own volume's actor stands 5,600 from Frenzy Farm's).
        const FString First = Key.Left(Key.Len() - 4);
        FBox Around;
        FString AroundName;
        for (const TPair<FString, TArray<FBox>>& Place : Data.PlacedPlaces)
        {
            const FVector Extent = Place.Value[0].GetExtent();
            if (Place.Key.EndsWith(*First, ESearchCase::IgnoreCase) && Extent.X * Extent.Y > Around.GetExtent().X * Around.GetExtent().Y)
            {
                Around = Place.Value[0];
                AroundName = Place.Key;
            }
        }
        if (Around.IsValid)
        {
            const FVector Stand = Around.GetCenter();
            Resolved.Places.Add({ AroundName, FBox(Stand, Stand), Stand });
            Resolved.Source = FString::Printf(L"round %s at %s", *AroundName, *Describe(Stand));
            Resolved.bFromLandmark = true;
            Resolved.bPivot = true;
            Resolved.Kind = L"things in a placed volume";
            return true;
        }
    }

    // A map POI nothing names: the middle of its region, the area the map reveals for it, which holds the volume.
    FVector Middle;
    int64_t Pixels = 0;
    if (!Family && bRegion && FindRegionMiddle(Data, BitId, Middle, Pixels))
    {
        // Only once every plot is there to name it: 13.00's Yacht_Foundation gets its level after the world is initialized
        // (SetDynamicFoundationTransform), and the middle of The Yacht's region is 9,500 from the ship.
        if (Data.bRetryLater && Data.HasQuestLocations())
        {
            Reason = FString::Printf(L"nothing names it yet, only its discovery region %d%s", BitId, *Tried);
            return false;
        }
        Resolved.Places.Add({ L"discovery region", FBox(Middle, Middle), Middle });
        Resolved.Source = FString::Printf(L"the middle of its discovery region %d (%lld pixels) at %s%s", BitId, Pixels, *Describe(Middle), *Tried);
        Resolved.bFromLandmark = true;
        Resolved.Kind = L"discovery mask";
        return true;
    }
    Reason = FString::Printf(L"no plot, actor class or %s names %s%s%s", BitId > 0 ? L"discovery region" : L"map name", *Subject.Name,
        BitId > 0 && !Data.Mask.Pixels ? *FString::Printf(L" (region %d, but the discovery mask is missing: %s)", BitId, *Data.Mask.Missing) : L"", Tried.IsEmpty() ? L"" : *Tried);
    return false;
}

// The place an Athena.Location tag names, its segments after the kind run together in lower case
// (Athena.Location.POI.CattyCorner -> cattycorner, Athena.Location.UnnamedPOI.BigBridge.Blue -> bigbridgeblue), as the
// quest tags name it (Athena.Quests.Vault.CattyCorner, Athena.Quests.Location.Under.BigBridgeBlue). Empty for other tags.
static FString PlaceKeyOf(const FString& TagName)
{
    const TArray<FString> Segments = TagSegments(TagName);
    if (Segments.Num() < 4 || Segments[0] != L"Athena" || Segments[1] != L"Location")
    {
        return FString();
    }
    FString Key;
    for (int32_t Index = 3; Index < Segments.Num(); ++Index)
    {
        Key += Segments[Index].ToLower();
    }
    return Key;
}

// Season 11 on: a quest volume for a thing in a place, Athena.Quests.<thing>.<place> (13.00's
// Athena.Quests.Vault.CattyCorner, whose name holds no word a level or class has: Catty Corner's vault is the plot
// Apollo_3x3_CC_Vault with Vault_Door_C and the Apollo_Vault_* floors and walls). The place is a volume already placed
// (Data.PlacedPlaces); the thing is the actors of the classes and the plots of the levels named for it inside that
// volume's box, or the space inside those actors when they are a room's walls. Epic's own volume is a brush placed over
// the thing in the server's map (cooked out of the client paks), so this is a best guess from the same map's contents.
// Numbered volumes are left to ResolveByName's sets.
static bool FindKindInPlace(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved, FString& OutTried)
{
    for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
    {
        TArray<FString> Segments = TagSegments(Tag.TagName.ToString());
        if (Segments.Num() < 4 || Segments[0] != L"Athena" || Segments[1] != L"Quests")
        {
            continue;
        }
        Segments.RemoveAt(0, 2);
        Segments.RemoveAll([](const FString& Segment) { return Segment == L"Location"; });
        // The place is the longest run of last segments that names one (BigBridgeBlue, or Big + Bridge + Blue).
        for (int32_t First = 1; First < Segments.Num(); ++First)
        {
            FString Key;
            FString PlaceName;
            for (int32_t Index = First; Index < Segments.Num(); ++Index)
            {
                Key += Segments[Index].ToLower();
                PlaceName += Segments[Index];
            }
            const TArray<FBox>* Boxes = Data.PlacedPlaces.Find(Key);
            if (!Boxes)
            {
                continue;
            }
            FString Thing;
            for (int32_t Index = 0; Index < First; ++Index)
            {
                Thing += (Thing.IsEmpty() ? L"" : L"_") + Segments[Index];
            }
            const TArray<FString> ThingWords = NameWords(Thing);
            if (ThingWords.Num() == 0)
            {
                continue;
            }
            // Under a bridge (Athena.Quests.Location.Under.BigBridgeBlue): the bridge volume's own outline, shrunk to the size
            // this one was saved with, from the foot of that volume to a wall and a half below the deck, where that
            // volume's actor stands. 12.61's own three lie so: within 8 m of the bridge volume's middle, tops 450 to 1,500 below.
            if (Data.HasQuestLocations() && ThingWords.Num() == 1 && ThingWords[0] == L"under" && Volume->CurrentFortPoiVolumeSize > 0.0f)
            {
                const FBox& Bridge = (*Boxes)[0];
                const FVector Middle = Bridge.GetCenter();
                const FVector* Deck = Data.PlacedPivots.Find(Key);
                constexpr float BelowDeck = 576.0f;
                const float Top = (Deck ? Deck->Z : Middle.Z) - BelowDeck;
                const float Height = Top - Bridge.Min.Z;
                const FVector Size = Bridge.Max - Bridge.Min;
                const float Flat = Volume->CurrentFortPoiVolumeSize - Height * Height;
                if (Height <= 0.0f || Flat <= 0.0f || Size.X <= 0.0f || Size.Y <= 0.0f)
                {
                    continue;
                }
                const float Shrink = FMath::Min(1.0f, FMath::Sqrt(Flat / (Size.X * Size.X + Size.Y * Size.Y)));
                const FVector Half(Size.X * Shrink * 0.5f, Size.Y * Shrink * 0.5f, 0.0f);
                const FBox Under(FVector(Middle.X - Half.X, Middle.Y - Half.Y, Bridge.Min.Z), FVector(Middle.X + Half.X, Middle.Y + Half.Y, Top));
                Resolved.Places.Add({ PlaceName, Under, Under.GetCenter() });
                Resolved.Source = FString::Printf(L"below %s's deck", *PlaceName);
                Resolved.bExact = true;
                Resolved.Kind = L"things in a placed volume";
                return true;
            }
            for (const FBox& PlaceBox : *Boxes)
            {
                const auto InPlace = [&PlaceBox](const FVector& Location)
                {
                    return Location.X >= PlaceBox.Min.X && Location.X <= PlaceBox.Max.X && Location.Y >= PlaceBox.Min.Y && Location.Y <= PlaceBox.Max.Y;
                };
                TArray<FPlace> Places;
                int32_t ActorCount = 0;
                FString Classes;
                for (const FActorClass& Class : Data.ActorClasses)
                {
                    if (!ContainsSequence(Class.Words, ThingWords))
                    {
                        continue;
                    }
                    const int32_t Before = Places.Num();
                    for (const FVector& Location : Class.Locations)
                    {
                        if (InPlace(Location))
                        {
                            Places.Add({ Class.Name, FBox(Location, Location), Location });
                        }
                    }
                    if (Places.Num() > Before)
                    {
                        ActorCount += Places.Num() - Before;
                        Classes += (Classes.IsEmpty() ? L"" : L", ") + Class.Name;
                    }
                }
                // A room: actors that stand round a space the volume was saved to fit in (13.00: the vault's walls, door, floor
                // and ceiling stand on the edges of 1,026 x 512 x 384, 1,209 corner to corner; the volume is 1,040). The volume
                // is inside them, the room's shape at its own size: a player at the closed door, on the roof or in the yard
                // round it (the plot's box) isn't in it.
                FBox Room;
                for (const FPlace& Place : Places)
                {
                    Room += Place.Origin;
                }
                const FVector RoomSize = Room.IsValid ? Room.Max - Room.Min : FVector();
                const float OwnSize = Volume->CurrentFortPoiVolumeSize;
                if (OwnSize > 0.0f && RoomSize.X > 0.0f && RoomSize.Y > 0.0f && RoomSize.Z > 0.0f && RoomSize.SizeSquared() >= OwnSize && RoomSize.SizeSquared() <= OwnSize * 4.0f)
                {
                    const FVector Middle = Room.GetCenter();
                    const FVector Half = Room.GetExtent() * FMath::Sqrt(OwnSize / RoomSize.SizeSquared());
                    Resolved.Places.Add({ PlaceName, FBox(Middle - Half, Middle + Half), Middle });
                    Resolved.Source = FString::Printf(L"inside the %s in %s's box: %d actors (%s) round %s - %s", *Thing, *PlaceName, ActorCount, *Classes, *Describe(Room.Min), *Describe(Room.Max));
                    Resolved.bExact = true;
                    Resolved.Kind = L"things in a placed volume";
                    return true;
                }
                FString Plots;
                for (const FPlot& Plot : Data.Plots)
                {
                    if (ContainsSequence(Plot.Words, ThingWords) && !IsTerrainTile(Data, Plot.Place) && InPlace(Plot.Place.Origin))
                    {
                        Places.Add(Plot.Place);
                        Plots += (Plots.IsEmpty() ? L"" : L", ") + Plot.Place.Name;
                    }
                }
                if (Places.Num() == 0)
                {
                    continue;
                }
                Resolved.Places = MoveTemp(Places);
                Resolved.Source = FString::Printf(L"the %s in %s's box: %d actors%s%s%s%s", *Thing, *PlaceName, ActorCount, Classes.IsEmpty() ? L"" : L" (", *Classes,
                    Classes.IsEmpty() ? L"" : L")", Plots.IsEmpty() ? L"" : *(L", plots " + Plots));
                Resolved.bInPlace = true;
                Resolved.Kind = L"things in a placed volume";
                return true;
            }
            OutTried += FString::Printf(L"; no actor class or level named *%s* in %s's box", *Thing, *PlaceName);
        }
    }
    return false;
}

static FVector BrushExtentOf(const AFortPoiVolume* Volume, ptrdiff_t BoundsOffset, FVector& OutOrigin);
static FVector BrushScaleOf(const AFortPoiVolume* Volume, const FVector& BrushExtent);
static FVector ScaledBy(const FVector& Point, const FVector& Scale);
static TArray<TArray<FVector>> FootprintOf(const UObject* Model, const FModelGeometry& Geometry, ptrdiff_t BoundsOffset);

// A quest volume drawn round a thing that stands turned in its own level: 14.00's Athena.Quests.Location.Quinjet in
// Apollo_3x3_quinjet_a, round a jet turned 30 and 500 off the level's origin. The saved size is the squared diagonal of the
// volume's box in the world: a brush of half sizes A and B turned by an angle has 8 A B sin(2 angle) more than unturned, which gives the
// angle back (1,009,267 for 300 x 700 x 256: 30.0). Where most of the level's building actors stand turned by it, the volume
// is one of them: turned as the most of them are, round their middle, on the floor its containers stand on.
static bool FindTurnedWithLevel(const AFortPoiVolume* Volume, const FPlace& Plot, const FWorldData& Data, FResolved& Resolved)
{
    FVector Origin;
    const FVector Extent = BrushExtentOf(Volume, Data.ModelBounds, Origin);
    const double Added = 8.0 * Extent.X * Extent.Y;
    const double SinTwice = Added > 0.0 ? (static_cast<double>(static_cast<float>(Volume->CurrentFortPoiVolumeSize)) - 4.0 * Extent.SizeSquared()) / Added : 0.0;
    if (SinTwice <= 0.02 || SinTwice > 1.0001)
    {
        return false;
    }
    const float Angle = static_cast<float>(std::asin(FMath::Min(SinTwice, 1.0)) * 90.0 / 3.14159265358979);
    const auto Within = [](float Yaw, float Turn)
    {
        const float Rest = FMath::Fmod(Yaw, Turn);
        return Rest < 0.0f ? Rest + Turn : Rest;
    };
    int32_t Count = 0;
    TArray<AActor*> Turned;
    TMap<int32_t, int32_t> Yaws;
    float Floor = FLT_MAX;
    for (AActor* Actor : GetActorsOf<ABuildingActor>(Data.World, Volume->GetLevel()))
    {
        ++Count;
        if (Cast<ABuildingContainer>(Actor))
        {
            Floor = FMath::Min(Floor, static_cast<float>(Actor->GetTransform().Translation.Z));
        }
        const float Yaw = Actor->GetTransform().Rotation.Rotator().Yaw;
        const float Rest = Within(Yaw - Plot.Yaw, 90.0f);
        if (FMath::Min(FMath::Abs(Rest - Angle), FMath::Abs(Rest - (90.0f - Angle))) <= 0.5f)
        {
            Turned.Add(Actor);
            ++Yaws.FindOrAdd(static_cast<int32_t>(std::lround(Within(Yaw, 360.0f))) % 360);
        }
    }
    if (Turned.Num() == 0 || Turned.Num() * 2 <= Count)
    {
        return false;
    }
    int32_t Most = 0;
    for (const TPair<int32_t, int32_t>& Yaw : Yaws)
    {
        if (Yaw.Value > Most)
        {
            Most = Yaw.Value;
            Resolved.Yaw = static_cast<float>(Yaw.Key);
        }
    }
    FBox Around;
    for (AActor* Actor : Turned)
    {
        Around += TurnedBy(Actor->GetTransform().Translation - Plot.Origin, -Resolved.Yaw);
    }
    const FVector Middle = Around.GetCenter();
    FVector Pivot = Plot.Origin + TurnedBy(FVector(Middle.X - Origin.X, Middle.Y - Origin.Y, 0.0f), Resolved.Yaw);
    Pivot.Z = (Floor < FLT_MAX ? Floor + Extent.Z : Plot.Origin.Z + Middle.Z) - Origin.Z;
    Resolved.Places.Add({ Plot.Name, FBox(Pivot, Pivot), Pivot });
    Resolved.Source = FString::Printf(L"the %d of its own level's %d building actors that stand turned %.0f, as it was saved", Turned.Num(), Count, Resolved.Yaw);
    Resolved.bFromLandmark = true;
    Resolved.bPivot = true;
    Resolved.bUnscaled = true;
    return true;
}

// Season 13 on: a volume in a plot's own level (Motorboat Mayhem's in Apollo_POI_BoatRace_001, the barges', the Big Rig's),
// not in the map's location volumes level. Its place in that level is cooked out, but its brush is drawn round the level's
// origin at about the plot's size, so it stands where the plot's foundation does, turned as it is. A quest volume for a
// thing in the level (13.20's Athena.Quests.DanceLocation.Crane, 12 m across, in Rickety Rig's Apollo_POI_Oilrig_07) stands
// on that thing: over the middle of the level's actors of the classes named for it, at the highest.
// The foundation of a building's lot stands in a corner of it (LF_5x9_Parent_C, LF_7x12_Parent_C), so a volume round it can
// miss what is built there: 13.00's five FrenzyFarmBarn volumes lay mostly beside it, and The Ark's left a side of the barge
// out. RestorePoiVolumes moves it over the level's building actors (Thing) where it doesn't hold them.
static bool FindInOwnLevel(const AFortPoiVolume* Volume, const FSubject& Subject, const FWorldData& Data, FResolved& Resolved)
{
    const UObject* Package = Volume->GetOutermost();
    const FString PackageName = Package ? Package->GetName() : FString();
    const FPlot* Own = PackageName.IsEmpty() ? nullptr : Data.Plots.FindByPredicate([&PackageName](const FPlot& Plot) { return Plot.Level.ToString().Equals(PackageName, ESearchCase::IgnoreCase); });
    if (const ULevel* const Level = Own ? nullptr : Volume->GetLevel())
    {
        Own = Data.Plots.FindByPredicate([Level](const FPlot& Plot) { return Plot.Loaded == Level; });
    }
    if (!Own)
    {
        return false;
    }
    const FPlace& Plot = Own->Place;
    Resolved.Kind = L"its own level's plot";
    const TArray<FString> ThingWords = NameWords(Subject.Name);
    if (HasTagUnder(Volume, L"Athena.Quests.") && SaysEnough(ThingWords))
    {
        FBox Things;
        int32_t Count = 0;
        for (AActor* Actor : GetActorsOf<ABuildingActor>(Data.World, Data.OnlyLevel))
        {
            if (Actor && Actor->GetOutermost() == Package && ContainsSequence(Words(Actor->GetClass()->GetName()), ThingWords))
            {
                Things += Actor->GetTransform().Translation;
                ++Count;
            }
        }
        if (Count > 0)
        {
            const FVector Top(Things.GetCenter().X, Things.GetCenter().Y, Things.Max.Z);
            Resolved.Places.Add({ Plot.Name, FBox(Top, Top), Top });
            Resolved.Source = FString::Printf(L"the top of the %d *%s* actors of its own level at %s", Count, *Subject.Name, *Describe(Top));
            Resolved.bFromLandmark = true;
            return true;
        }
    }
    // 14.20's Athena.Location.Meta.BirthdayCake.01 to .10 (dance at the birthday cakes), 5 m round: each level has one with its cake. The
    // cake is only there during the event (BP_CalendarProps, BE01), and the spawner of its slices always, 30 or less from it.
    if (HasTagUnder(Volume, L"Athena.Location.Meta.BirthdayCake."))
    {
        const FName Slices(L"Loot_ForagedItem_TempEvent");
        const AActor* Cake = nullptr;
        int32_t Count = 0;
        for (AActor* Actor : GetActorsOf<ABGAConsumableSpawner>(Data.World, Data.OnlyLevel))
        {
            if (Actor && Actor->GetOutermost() == Package && static_cast<ABGAConsumableSpawner*>(Actor)->SpawnLootTierGroup == Slices)
            {
                Cake = Actor;
                ++Count;
            }
        }
        if (Count == 1)
        {
            const FVector Middle = Cake->GetTransform().Translation;
            Resolved.Places.Add({ Plot.Name, FBox(Middle, Middle), Middle });
            Resolved.Source = FString::Printf(L"the spawner of its cake's slices at %s", *Describe(Middle));
            Resolved.bFromLandmark = true;
            return true;
        }
    }
    if (HasTagUnder(Volume, L"Athena.Quests.") && FindTurnedWithLevel(Volume, Plot, Data, Resolved))
    {
        return true;
    }
    Resolved.Places.Add({ Plot.Name, FBox(Plot.Origin, Plot.Origin), Plot.Origin });
    Resolved.Source = FString::Printf(L"the plot its own level streams in at %s", *Describe(Plot.Origin));
    TArray<float> Xs;
    TArray<float> Ys;
    TArray<float> Zs;
    for (AActor* Actor : GetActorsOf<ABuildingActor>(Data.World, Data.OnlyLevel))
    {
        if (Actor && Actor->GetOutermost() == Package)
        {
            const FVector Location = Actor->GetTransform().Translation;
            Xs.Add(Location.X);
            Ys.Add(Location.Y);
            Zs.Add(Location.Z);
        }
    }
    if (Xs.Num() > 0)
    {
        // Without the outermost fiftieth on each side: a buoy or a crane's hook far off the barge.
        const int32_t Skipped = Xs.Num() / 50;
        const int32_t Last = Xs.Num() - 1 - Skipped;
        for (TArray<float>* Axis : { &Xs, &Ys, &Zs })
        {
            Sort(Axis->GetData(), Axis->Num(), [](float A, float B) { return A < B; });
        }
        Resolved.Thing = FBox(FVector(Xs[Skipped], Ys[Skipped], Zs[Skipped]), FVector(Xs[Last], Ys[Last], Zs[Last]));
        Resolved.Source += FString::Printf(L", its %d building actors at %s - %s", Xs.Num(), *Describe(Resolved.Thing.Min), *Describe(Resolved.Thing.Max));
    }
    Resolved.bFromLandmark = true;
    Resolved.bPivot = true;
    Resolved.Yaw = Plot.Yaw;
    return true;
}

// The place an end is meant of by a tag Athena.Quests.Location.<place>.Top or .Bottom (PlaceKeyOf), empty for other volumes.
static FString EndPlaceOf(const AFortPoiVolume* Volume, bool& bOutTop)
{
    for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
    {
        const TArray<FString> Segments = TagSegments(Tag.TagName.ToString());
        if (Segments.Num() == 5 && Segments[0] == L"Athena" && Segments[1] == L"Quests" && (Segments[4] == L"Top" || Segments[4] == L"Bottom"))
        {
            bOutTop = Segments[4] == L"Top";
            return Segments[3].ToLower();
        }
    }
    return FString();
}

// 13.20's NoSwimming.07 and .08 are also WaterfallGorge.Bottom and .Top (the sandcastle quest's swim up the falls): of the
// No Swimming signs in the gorge's volume, the lowest and the highest. 12.61's own volumes 07 and 08 are those two signs'.
static bool FindEndOfPlace(const AFortPoiVolume* Volume, const TArray<FString>& SubjectWords, const FWorldData& Data, FResolved& Resolved)
{
    bool bTop = false;
    const FString Key = EndPlaceOf(Volume, bTop);
    const TArray<FBox>* Boxes = Key.IsEmpty() || SubjectWords.Num() < 2 ? nullptr : Data.PlacedPlaces.Find(Key);
    if (!Boxes)
    {
        return false;
    }
    const FActorClass* FoundClass = nullptr;
    FVector End;
    for (const FActorClass& Class : Data.ActorClasses)
    {
        if (!NamesSubject(Class.Words, SubjectWords))
        {
            continue;
        }
        for (const FVector& Location : Class.Locations)
        {
            const bool bInPlace = Boxes->ContainsByPredicate([&Location](const FBox& Box)
            {
                return Location.X > Box.Min.X && Location.X < Box.Max.X && Location.Y > Box.Min.Y && Location.Y < Box.Max.Y;
            });
            if (bInPlace && (!FoundClass || (bTop ? Location.Z > End.Z : Location.Z < End.Z)))
            {
                FoundClass = &Class;
                End = Location;
            }
        }
    }
    if (!FoundClass)
    {
        return false;
    }
    Resolved.Places.Add({ FoundClass->Name, FBox(End, End), End });
    Resolved.Source = FString::Printf(L"the %s of the %s actors in %s's box at %s", bTop ? L"highest" : L"lowest", *FoundClass->Name, *Key, *Describe(End));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"things in a placed volume";
    return true;
}

// Season 11 on: volumes that share one quest tag, each over one of a few like things:
// - Athena.Quests.Location.SlurpVat (two): the building actors named *Vat* (Slurpy Swamp's Apollo_Fac_Vat_01_2 and
//   Apollo_Fac_Vat_2, whose class has another name; 12.61's own volumes are centred on those two).
// - 13.20's Athena.Location.Quest.SmokeStack.Bottom (two, 44 m across; Season 13's quest for landing a Choppa at Steamy
//   Stacks): the updraft actors in its two cooling towers. Nothing names a smoke stack there, so this rests on the quest's
//   place and on there being two of them.
// - 15.10's Athena.Quests.Location.TomatoShrine (two, near Pizza Pit and the Pizza Food Truck; "Ignite and dance at a Tomato Shrine"):
//   the shrines' fire pots, in the quest's own overlay levels. The food truck's is the first by position and its volume the second by name.
// - 15.21's Athena.Quests.Location.StoneStatue (22; Quest_S15_W9_VR_Q05, "Emote at stone statues"): Misty Meadows' 22 stone Fishsticks, the
//   only place on the island with that many of one kind (Steamy Stacks' side has one more). Which has which volume is a guess, any counts.
static bool FindSameTagActors(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    if (Volume->LocationTags.Num() == 0)
    {
        return false;
    }
    const FName TagName = Volume->LocationTags.GameplayTags[0].TagName;
    const TArray<const AFortPoiVolume*>* Same = Data.SameTag.Find(TagName);
    const bool bVat = TagName == FName(L"Athena.Quests.Location.SlurpVat");
    const bool bStack = TagName == FName(L"Athena.Location.Quest.SmokeStack.Bottom");
    const bool bShrine = TagName == FName(L"Athena.Quests.Location.TomatoShrine");
    const bool bStatue = TagName == FName(L"Athena.Quests.Location.StoneStatue");
    if (!Same || (!bVat && !bStack && !bShrine && !bStatue))
    {
        return false;
    }
    TArray<FPlace> Places;
    if (bVat)
    {
        for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Data.World, ABuildingActor::StaticClass()))
        {
            const FString Name = Actor ? Actor->GetName() : FString();
            if (Name.Contains(L"Vat", ESearchCase::CaseSensitive) && Words(Name).Contains(FString(L"vat")))
            {
                const FVector Location = Actor->GetTransform().Translation;
                Places.Add({ Name, FBox(Location, Location), Location });
            }
        }
    }
    for (const FActorClass& Class : Data.ActorClasses)
    {
        const bool bIsOne = bStack ? Class.Name.Equals(L"BGA_Vortex_Area_Effect_CoolingTower_C") : bShrine && Class.Name.Equals(L"B_TomatoHead_TomatoFirePot_C");
        for (int32_t Index = 0; bIsOne && Index < Class.Locations.Num(); ++Index)
        {
            Places.Add({ Class.Name, FBox(Class.Locations[Index], Class.Locations[Index]), Class.Locations[Index] });
        }
    }
    if (bStatue)
    {
        TMap<FName, TArray<FPlace>> StatuesOfLevel;
        for (const FActorClass& Class : Data.ActorClasses)
        {
            for (int32_t Index = 0; Class.Name.StartsWith(L"Apollo_Coastal_FishStick_Statue_") && Index < Class.Locations.Num(); ++Index)
            {
                StatuesOfLevel.FindOrAdd(Class.Levels[Index]).Add({ Class.Name, FBox(Class.Locations[Index], Class.Locations[Index]), Class.Locations[Index] });
            }
        }
        for (const TPair<FName, TArray<FPlace>>& Statues : StatuesOfLevel)
        {
            if (Statues.Value.Num() == Same->Num())
            {
                Places = Statues.Value;
            }
        }
    }
    const int32_t Rank = Same->Find(Volume);
    if (Places.Num() != Same->Num() || Rank < 0)
    {
        return false;
    }
    SortByPosition(Places);
    const int32_t Turn = bShrine ? Places.Num() - 1 - Rank : Rank;
    Resolved.Places.Add(Places[Turn]);
    Resolved.bPivot = bVat;
    Resolved.Source = FString::Printf(L"%s, no. %d of %d by position, at %s", *Places[Turn].Name, Turn + 1, Places.Num(), *Describe(Places[Turn].Origin));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"actor names";
    return true;
}

// 14.00's Athena.Quests.SentDance.01 to .04 (dance on a Sentinel's head): the tops of the four heads in the Sentinel Graveyard.
// Which has which number isn't in the build: they take them in order of position, and the quest asks for different ones.
static bool FindSentinelHead(const FSubject& Subject, const FWorldData& Data, FResolved& Resolved)
{
    const FFamily* const Family = Subject.Family.Equals(L"Athena.Quests.SentDance") ? Data.Families.Find(Subject.Family) : nullptr;
    const int32_t Rank = Family ? Family->Numbers.Find(Subject.Number) : -1;
    if (Rank < 0)
    {
        return false;
    }
    TArray<FPlace> Heads;
    for (const FMeshActor& Head : MeshActorsOf(Data.World, L"S_Hightower_Head"))
    {
        const FVector Top(Head.Box.GetCenter().X, Head.Box.GetCenter().Y, Head.Box.Max.Z);
        Heads.Add({ Head.Mesh, FBox(Top, Top), Top });
    }
    if (Heads.Num() != Family->Numbers.Num())
    {
        return false;
    }
    SortByPosition(Heads);
    Resolved.Places.Add(Heads[Rank]);
    Resolved.Source = FString::Printf(L"the top of the Sentinel's head no. %d of %d by position at %s", Rank + 1, Heads.Num(), *Describe(Heads[Rank].Origin));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"actor names";
    return true;
}

// 14.10's quest volumes round one mesh of a level:
// - Athena.Quests.Wasabi.HeadActivate (quest_s14_wasabi_q03b, the secret style of Wolverine's Trophy): the neck of the one Sentinel
//   in the graveyard without a head, its bare cables.
// - Athena.Quests.OnyxLand (quest_s14_w3_q04, "Visit Panther's Prowl"): the panther's statue. The volume is a little larger than
//   the statue's own box on every axis (800 x 2200 x 1250 by 515 x 2029 x 1037).
static bool FindQuestMesh(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    const auto HasTag = [Volume](const wchar_t* Tag) { return Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(Tag))); };
    TArray<FMeshActor> Things;
    if (HasTag(L"Athena.Quests.Wasabi.HeadActivate"))
    {
        FName Headless;
        int32_t Count = 0;
        for (const FMeshActor& Body : MeshActorsOf(Data.World, L"S_Hightower_Body"))
        {
            if (MeshActorsOf(Data.World, L"S_Hightower_Head", Body.Level).Num() == 0)
            {
                Headless = Body.Level;
                ++Count;
            }
        }
        // More than one: a head hasn't loaded yet.
        if (Count == 1)
        {
            Things = MeshActorsOf(Data.World, L"Hightower_CableSet", Headless);
        }
    }
    else if (HasTag(L"Athena.Quests.OnyxLand"))
    {
        Things = MeshActorsOf(Data.World, L"S_Hightower_Landmark_PantherStatue_0");
    }
    if (Things.Num() != 1)
    {
        return false;
    }
    const FVector Middle = Things[0].Box.GetCenter();
    Resolved.Places.Add({ Things[0].Mesh, FBox(Middle, Middle), Middle });
    Resolved.Source = FString::Printf(L"the middle of %s at %s", *Things[0].Mesh, *Describe(Middle));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"actor names";
    return true;
}

// 14.20's quest volumes inside a building:
// - Athena.Quests.Vault.DoomsDomain (quest_s14_w7_q03, "Enter the Vault in Doom's Domain"): the inside of the Vault of Doom.
// - Athena.Quests.Location.TomatoHouse.Lettuce.* (quest_s14_w7_q05, "Discover Tony Stark's hidden Lake House laboratory"; any of the
//   four counts): the rooms of the cellar under the Stark Lake House.
// And 15.10's Athena.Location.Quest.EmpBox (FortPoiVolume_Quest_EmporersBox): the emperor's box of the Colossal Coliseum, where its two
// thrones are.
static bool FindQuestRoom(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    const auto HasTag = [Volume](const wchar_t* Tag) { return Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(Tag))); };
    if (HasTag(L"Athena.Quests.Vault.DoomsDomain"))
    {
        const FBox Vault = DoomsVault(Data);
        if (!Vault.IsValid)
        {
            return false;
        }
        Resolved.Places.Add({ L"the Vault of Doom", FBox(Vault.GetCenter(), Vault.GetCenter()), Vault.GetCenter() });
        Resolved.Source = FString::Printf(L"the vault behind Doom's keycard lock at %s", *Describe(Vault.GetCenter()));
        Resolved.bFromLandmark = true;
        Resolved.Kind = L"actor names";
        return true;
    }
    if (HasTag(L"Athena.Location.Quest.EmpBox"))
    {
        const FActorClass* const Thrones = Data.ActorClasses.FindByPredicate([](const FActorClass& Class) { return Class.Name.Equals(L"Apollo_Coliseum_Chair_01_C"); });
        if (!Thrones || Thrones->Locations.Num() == 0)
        {
            return false;
        }
        FBox Seats;
        for (const FVector& Location : Thrones->Locations)
        {
            Seats += Location;
        }
        const FVector Middle = Seats.GetCenter();
        Resolved.Places.Add({ Thrones->Name, FBox(Middle, Middle), Middle });
        Resolved.Source = FString::Printf(L"the middle of the Coliseum's %d thrones at %s", Thrones->Locations.Num(), *Describe(Middle));
        Resolved.bFromLandmark = true;
        Resolved.Kind = L"actor classes";
        return true;
    }
    // The middles of the rooms in the house's own frame, as the walls and doorways of Apollo_5x5_SL_House_a's cellar have them. Nothing in
    // the level names a room, so these are fixed; the volumes' brushes (340 high) are each room's size less its walls. The entry is
    // behind the garage door, the armory behind the suits' case. Lift is a best guess: of the two rooms with lifts the one whose door is on
    // the same side as the armory's, as the brush is the armory's too.
    struct FRoom
    {
        const wchar_t* Tag;
        FVector Middle;
    };
    static const FRoom Rooms[] =
    {
        { L"Athena.Quests.Location.TomatoHouse.Lettuce.Main", FVector(-1280.0f, 1024.0f, -192.0f) },
        { L"Athena.Quests.Location.TomatoHouse.Lettuce.Entry", FVector(0.0f, 1024.0f, -192.0f) },
        { L"Athena.Quests.Location.TomatoHouse.Lettuce.Lift", FVector(-1024.0f, 2048.0f, -192.0f) },
        { L"Athena.Quests.Location.TomatoHouse.Lettuce.Armory", FVector(-2048.0f, 2048.0f, -192.0f) },
    };
    const FRoom* Room = nullptr;
    for (const FRoom& Candidate : Rooms)
    {
        Room = HasTag(Candidate.Tag) ? &Candidate : Room;
    }
    const FActorClass* const Suits = Room ? Data.ActorClasses.FindByPredicate([](const FActorClass& Class) { return Class.Name.Equals(L"Apollo_HighTower_SLC_ArmorCase_01_C"); }) : nullptr;
    if (!Suits)
    {
        return false;
    }
    for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
    {
        if (!ContainsSequence(PlotWords, { L"sl", L"house" }))
        {
            continue;
        }
        for (int32_t Index = 0; Index < Suits->Locations.Num(); ++Index)
        {
            // The house whose cellar has the suits where the table says the armory is.
            const FVector Off = TurnedBy(Suits->Locations[Index] - Plot.Origin, -Plot.Yaw) - Rooms[3].Middle;
            if (Suits->Levels[Index] != Level || FMath::Abs(Off.X) > 256.0f || FMath::Abs(Off.Y) > 256.0f || FMath::Abs(Off.Z) > 192.0f)
            {
                continue;
            }
            const FVector Middle = Plot.Origin + TurnedBy(Room->Middle, Plot.Yaw);
            Resolved.Places.Add({ Plot.Name, FBox(Middle, Middle), Middle });
            Resolved.Source = FString::Printf(L"its room in the lake house's cellar at %s", *Describe(Middle));
            Resolved.bFromLandmark = true;
            Resolved.bPivot = true;
            Resolved.Yaw = Plot.Yaw;
            Resolved.Kind = L"actor names";
            return true;
        }
    }
    return false;
}

// The number a name gives the thing it is named for: the first of two digits or more after the thing's words
// (Apollo_JetLanding_5x5_01 for "jetlanding": 1; BP_Decal_Wasabi_Marking_06_11 for "wasabimarking": 6). -1 without one.
static int32_t NumberOfThing(const TArray<FString>& NameWords, const FString& Thing)
{
    for (int32_t Start = 0; Start < NameWords.Num(); ++Start)
    {
        FString Joined;
        int32_t Index = Start;
        while (Index < NameWords.Num() && Joined.Len() < Thing.Len())
        {
            Joined += NameWords[Index++];
        }
        for (; Joined.Equals(*Thing, ESearchCase::IgnoreCase) && Index < NameWords.Num(); ++Index)
        {
            if (NameWords[Index].Len() > 1 && IsNumber(NameWords[Index]))
            {
                return FCString::Atoi(*NameWords[Index]);
            }
        }
    }
    return -1;
}

// 14.00: a numbered volume whose thing has the same number in its own name. It needs no count and no order, so it comes before
// ResolveByName:
// - The one plot, on or off, of a level named for the subject (UnNamedPOI.Jetlanding.NN: Apollo_JetLanding_5x5_NN, all off until
//   BP_QuinnJet_ControlTower turns the match's own on).
// - The one actor named for the tag's last two words (Quest.Wasabi.Marking.NN: Weeping Woods' BP_Decal_Wasabi_Marking_NN, which
//   aren't in the region of the discovery mask the volumes name).
static bool FindNumberedThing(const AFortPoiVolume* Volume, const FSubject& Subject, const FWorldData& Data, FResolved& Resolved)
{
    if (!Data.HasQuestLocations() || Subject.Number <= 0 || Subject.Family.IsEmpty())
    {
        return false;
    }
    TArray<FPlace> Things = PlotsOnOrOff(Data.World, [&Subject](const TArray<FString>& LevelWords) { return NumberOfThing(LevelWords, Subject.Name) == Subject.Number; });
    const bool bPlot = Things.Num() > 0;
    const TArray<FString> Segments = TagSegments(Subject.Family);
    if (!bPlot && Segments.Num() > 1)
    {
        const FString Parent = Segments[Segments.Num() - 2];
        TArray<FString> ThingWords = Words(Parent);
        ThingWords.Append(Words(Subject.Name));
        const FString Thing = Parent + Subject.Name;
        for (const FActorClass& Class : Data.ActorClasses)
        {
            if (!NamesSubject(Class.Words, ThingWords))
            {
                continue;
            }
            for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(Data.World, Class.Class))
            {
                if (Actor && Actor->GetClass() == Class.Class && NumberOfThing(Words(Actor->GetName()), Thing) == Subject.Number)
                {
                    const FVector Location = Actor->GetTransform().Translation;
                    Things.Add({ Actor->GetName(), FBox(Location, Location), Location });
                }
            }
        }
    }
    if (Things.Num() != 1)
    {
        return false;
    }
    const FVector Middle = Things[0].Box.GetCenter();
    const FVector Stand(Middle.X, Middle.Y, Things[0].Origin.Z);
    Resolved.Places.Add({ Things[0].Name, FBox(Stand, Stand), Stand });
    Resolved.Source = FString::Printf(L"the %s with its number (%s) at %s", bPlot ? L"plot" : L"actor", *Things[0].Name, *Describe(Stand));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"its own number";
    return true;
}

namespace
{
    // A volume whose place is asked for (Resolve).
    struct FPlaceQuery
    {
        const AFortPoiVolume* Volume;
        const FSubject& Subject;
        const FWorldData& Data;
        // Where 12.61 has it, or null (Season12Transforms), and whether the volume has grown since (HasGrownSinceSeason12).
        const FVector* OwnLocation;
        bool bOwnGrown;
        // The widest half of its brush and of its own size (ResolveByName's groups).
        float PlotMargin;
        float OwnMargin;
        TArray<FString> SubjectWords;
        // Before Season 11 a biome's plots come last: 9.00's two jungles share their tag, so it doesn't say which is which,
        // and its desert, jungle and lava plots have the biome in their name.
        bool bNameFirst;
    };

    // One source of places. Find gives Resolved its Places, or false (with why in Reason, where it has more to say than that
    // nothing names the volume).
    struct FPlaceSource
    {
        bool (*Find)(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason);
        EPlaceTrust Trust;
        // It gives a numbered set's places together: the volume takes the one of its number.
        bool bWholeSet = false;
    };
}

static bool FindPlotTags(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    if (Query.bNameFirst)
    {
        return false;
    }
    AddTaggedPlots(Query.Volume, Query.Data, Resolved);
    if (const FString NamedPlace = Query.Data.bMapPoiData && Resolved.Places.Num() == 0 ? NamedPlaceOf(Query.Volume).ToLower() : FString(); NamedPlace.Len() > 1 && !IsNumber(NamedPlace))
    {
        for (const TPair<FName, TArray<FPlace>>& Plots : Query.Data.TaggedPlots)
        {
            const FString Tag = Plots.Key.ToString();
            int32_t Dot = -1;
            Tag.FindLastChar(L'.', Dot);
            if (Tag.Mid(Dot + 1).ToLower().Equals(NamedPlace))
            {
                Resolved.Places.Append(Plots.Value);
                Resolved.PlotTag = Plots.Key;
                Resolved.Source = FString::Printf(L"its name: the plots the world settings tag %s", *Tag);
                break;
            }
        }
    }
    if (Resolved.Places.Num() == 0)
    {
        return false;
    }
    Resolved.bFromMapData = true;
    Resolved.Kind = L"plot tags";
    FString CameraSource;
    FindCameras(Query.Volume, Query.SubjectWords, Query.Data, Resolved.Cameras, CameraSource);
    return true;
}

static bool FindBiomePlotTags(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    if (!Query.bNameFirst)
    {
        return false;
    }
    Resolved.Source.Empty();
    AddTaggedPlots(Query.Volume, Query.Data, Resolved);
    return Resolved.Places.Num() > 0;
}

// Whether the quest data's place for a volume whose brush still is 12.61's is wrong: so far from where 12.61's own server
// level has the volume that the two boxes don't touch. The volume is what the server tested; the row only marks the map.
static bool IsQuestLocationAstray(const FVector& Marked, const FVector& Season12Location, float WidestHalf)
{
    return FMath::Max(FMath::Abs(Marked.X - Season12Location.X), FMath::Abs(Marked.Y - Season12Location.Y)) > WidestHalf * 2.0f;
}

// Whether the quest data only marks the place on the map (the table's rows for the named places, up to 6,800 from the volume's
// middle: Retail Row's), while 12.61's own server level has the volume itself.
static bool IsOnlyMarked(bool bPivot, const FVector* Season12Location, bool bGrown)
{
    return !bPivot && Season12Location && !bGrown;
}

// Season 11 on, where no plot is tagged for it (12.50 on: none is): the place the challenge map marks for its tag, the
// build's own location for it, standing over it as over a landmark (its own size).
static constexpr const wchar_t* RiverTag = L"Athena.Location.Quests.PowerPlantRiver";
static bool FindQuestIndicatorPlace(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    FVector Marked;
    FString MarkedSource;
    if (!Query.Data.bMapPoiData || !FindQuestIndicatorLocation(Query.Volume, Query.Data, Marked, Resolved.bPivot, MarkedSource))
    {
        return false;
    }
    // The table's one row for the river is the first of its three volumes' (Winter2021Transforms).
    if (Query.OwnLocation && HasTagUnder(Query.Volume, RiverTag))
    {
        return false;
    }
    if (IsOnlyMarked(Resolved.bPivot, Query.OwnLocation, Query.bOwnGrown)
        || (Query.OwnLocation && IsQuestLocationAstray(Marked, *Query.OwnLocation, Query.OwnMargin)))
    {
        return false;
    }
    Resolved.Places.Add({ L"quest indicator data", FBox(Marked, Marked), Marked });
    Resolved.Source = FString::Printf(L"%s at %s", *MarkedSource, *Describe(Marked));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"quest indicator data";
    return true;
}

static bool FindSeason12Place(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    if (!Query.Data.HasQuestLocations() || !Query.OwnLocation || Query.bOwnGrown)
    {
        return false;
    }
    // 15.00 moved the starter island to the other side of the sea and kept its volume's size: its warmup starts tell.
    if (Query.Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(L"Athena.Location.Biome.StarterIsland"))))
    {
        const FBox Starts = FindWarmupStarts(Query.Data);
        if (Starts.IsValid && std::hypot(Starts.GetCenter().X - Query.OwnLocation->X, Starts.GetCenter().Y - Query.OwnLocation->Y) > Query.OwnMargin)
        {
            return false;
        }
    }
    // 15.10's own rows come first there, and it keeps few of the older ones' volumes.
    const bool bSnowdown = Packed::Changelist() >= Snowdown2020Changelist;
    const bool bRiver = HasTagUnder(Query.Volume, RiverTag);
    Resolved.Places.Add({ bRiver ? L"the river" : bSnowdown ? L"Epic's volume" : L"12.61's volume", FBox(*Query.OwnLocation, *Query.OwnLocation), *Query.OwnLocation });
    Resolved.Source = FString(bRiver ? L"its stretch of the river, at " : bSnowdown ? L"where Epic's server level has it, at " : L"where 12.61 has it, at ") + Describe(*Query.OwnLocation);
    Resolved.bFromLandmark = true;
    Resolved.bPivot = true;
    Resolved.Kind = L"12.61's own transforms";
    return true;
}

// A quest volume Epic has made larger since 12.61 (HasGrownSinceSeason12): round the same middle, as the editor scales one.
static bool FindGrownSeason12Place(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    FPlaceQuery Same = Query;
    Same.bOwnGrown = false;
    if (!Query.bOwnGrown || !FindSeason12Place(Same, Resolved, Reason))
    {
        return false;
    }
    Resolved.Source += L", larger since";
    Resolved.Kind = L"12.61's volume, larger since";
    return true;
}

// 15.20's Athena.Quests.Location.Nightmarepod (quest_s15_nightmare_q01, "Find mysterious pod"): the plot of the crashed pod in Stealthy
// Stronghold, Apollo_1x1_NightmareShip.
static bool FindMysteriousPod(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    if (!Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(L"Athena.Quests.Location.Nightmarepod"))))
    {
        return false;
    }
    for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
    {
        if (ContainsSequence(PlotWords, { L"nightmare", L"ship" }))
        {
            Resolved.Places.Add({ Plot.Name, FBox(Plot.Origin, Plot.Origin), Plot.Origin });
            Resolved.Source = FString::Printf(L"the plot of the pod at %s", *Describe(Plot.Origin));
            Resolved.bFromLandmark = true;
            Resolved.Kind = L"actor names";
            return true;
        }
    }
    return false;
}

// 15.30's Kit's Cantina (Athena.Location.UnNamedPOI.KitsKantina, in Butter Barn's place): its own level is Apollo_9x12_WateringHole_001, which
// the name says nothing of.
static bool FindKitsCantina(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    if (!Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(L"Athena.Location.UnNamedPOI.KitsKantina"))))
    {
        return false;
    }
    for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
    {
        if (ContainsSequence(PlotWords, { L"watering", L"hole" }))
        {
            Resolved.Places.Add({ Plot.Name, FBox(Plot.Origin, Plot.Origin), Plot.Origin });
            Resolved.Source = FString::Printf(L"the plot of the cantina at %s", *Describe(Plot.Origin));
            Resolved.bFromLandmark = true;
            Resolved.Kind = L"actor names";
            return true;
        }
    }
    return false;
}

// 15.21's Athena.Quests.Location.NightmareApartment (quest_s15_nightmare_q07, "Visit Predator's apartment in Hunter's Haven as Predator"):
// the room of the Predator's things (Apollo_HH_Nightmare_Medkit, _Platform, _WeaponRack) in Apollo_HH_5x9_a.
static bool FindPredatorsApartment(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    if (!Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(L"Athena.Quests.Location.NightmareApartment"))))
    {
        return false;
    }
    FBox Things;
    for (const FActorClass& Class : Data.ActorClasses)
    {
        for (int32_t Index = 0; Class.Name.StartsWith(L"Apollo_HH_Nightmare_") && Index < Class.Locations.Num(); ++Index)
        {
            Things += Class.Locations[Index];
        }
    }
    // Its level isn't there yet: tried again when the match starts.
    if (!Things.IsValid)
    {
        return false;
    }
    const FVector Middle = Things.GetCenter();
    Resolved.Places.Add({ L"the Predator's apartment", FBox(Middle, Middle), Middle });
    Resolved.Source = FString::Printf(L"the middle of the Predator's things at %s", *Describe(Middle));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"actor classes";
    return true;
}

// 15.20's Athena.Location.Quests.SwampHouse.01 to .10 (Quest_S15_W7_VR_Q01, "Visit Houses in Slurpy Swamp in One Match", any three), in a
// quest overlay level of the whole island (Apollo_SlurpySwamp_QuestOverlay), so nothing says where they stood: the swamp's houses and
// shacks. A best guess which is which, the larger volumes on the larger houses, as each counts the same. The build has twelve such plots,
// the two smallest shacks get none.
static bool FindSwampHouse(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    static constexpr const wchar_t* Family = L"Athena.Location.Quests.SwampHouse.";
    if (!HasTagUnder(Volume, Family))
    {
        return false;
    }
    struct FRanked
    {
        FString Name;
        float Size;
        FVector Middle;
    };
    const auto LargestFirst = [](const FRanked& A, const FRanked& B)
    {
        return A.Size != B.Size ? A.Size > B.Size : FCString::Strcmp(*A.Name, *B.Name) < 0;
    };
    TArray<FRanked> Numbers;
    for (const TPair<FName, TArray<const AFortPoiVolume*>>& Same : Data.SameTag)
    {
        const FString Name = Same.Key.ToString();
        if (Name.StartsWith(Family, ESearchCase::IgnoreCase))
        {
            float Size = 0.0f;
            for (const AFortPoiVolume* Other : Same.Value)
            {
                Size = FMath::Max(Size, Other->CurrentFortPoiVolumeSize);
            }
            Numbers.Add({ Name, Size, FVector() });
        }
    }
    TArray<FRanked> Houses;
    for (const auto& [Plot, PlotWords, Level, Loaded] : Data.Plots)
    {
        if (!PlotWords.Contains(FString(L"swamp")) || (!PlotWords.Contains(FString(L"house")) && !PlotWords.Contains(FString(L"shack"))))
        {
            continue;
        }
        FBox Built;
        for (AActor* Actor : Loaded ? GetActorsOf<ABuildingActor>(Data.World, Loaded) : TArray<AActor*>())
        {
            Built += Actor->GetTransform().Translation;
        }
        // Its level isn't there yet: tried again when the match starts.
        if (!Built.IsValid)
        {
            return false;
        }
        // The brushes are 512 high: from the house's foundation on, or a dock house's dock.
        const FVector Middle(Built.GetCenter().X, Built.GetCenter().Y, Plot.Origin.Z + 256.0f);
        // Two of the plots stream the same shack.
        Houses.Add({ Plot.Name + Describe(Plot.Origin), static_cast<float>((Built.Max - Built.Min).SizeSquared()), Middle });
    }
    Sort(Numbers.GetData(), Numbers.Num(), LargestFirst);
    Sort(Houses.GetData(), Houses.Num(), LargestFirst);
    const FString Own = Volume->LocationTags.GameplayTags[0].TagName.ToString();
    const int32_t Rank = Numbers.IndexOfByPredicate([&Own](const FRanked& Number) { return Number.Name.Equals(Own); });
    if (Rank < 0 || Rank >= Houses.Num())
    {
        return false;
    }
    const FVector Middle = Houses[Rank].Middle;
    Resolved.Places.Add({ Houses[Rank].Name, FBox(Middle, Middle), Middle });
    Resolved.Source = FString::Printf(L"the swamp's house no. %d of %d by size", Rank + 1, Houses.Num());
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"actor names";
    return true;
}

// 15.50's Athena.Quests.RestaurantKitchen.01 to .07 (Quest_S15_W14_VR_Q04, "Visit different restaurant kitchens", any two), in the quest
// overlay levels of the restaurants' places (BattlepassS15_LevelOverlay_Config): each is 1.5 to 4 times a kitchen of its base level's, and
// its place in that level is cooked out. So: the building with the restaurant, its floor (two volumes one storey high in Craggy Cliffs,
// whose fish restaurant has a kitchen on both) and the turn from the building to the brush that fits the kitchen's shape. A best guess:
// of Sweaty Sands' three shops with a kitchen, the two largest.
struct FRestaurantKitchen
{
    const wchar_t* Tag;
    const wchar_t* Level;
    int32_t Floor;
    float Turn;
};
static constexpr FRestaurantKitchen RestaurantKitchens[] =
{
    { L"Athena.Quests.RestaurantKitchen.01", L"Apollo_BB_7x12_Restaurant_a", 0, 0.0f },
    { L"Athena.Quests.RestaurantKitchen.02", L"Apollo_Pretzel_5x9_DB", 0, 90.0f },
    { L"Athena.Quests.RestaurantKitchen.03", L"Apollo_BB_3x3_House_c", 0, 0.0f },
    { L"Athena.Quests.RestaurantKitchen.04", L"Apollo_BB_3x3_House_c", 1, 0.0f },
    { L"Athena.Quests.RestaurantKitchen.05", L"Apollo_5x5_SS_ResCom3", 0, 90.0f },
    { L"Athena.Quests.RestaurantKitchen.06", L"Apollo_5x5_SS_ResCom1", 0, 90.0f },
    { L"Athena.Quests.RestaurantKitchen.07", L"Apollo_5x5_Pretzel_Restaurant_01", 0, 0.0f },
};

static bool FindRestaurantKitchen(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    if (!HasTagUnder(Volume, L"Athena.Quests.RestaurantKitchen."))
    {
        return false;
    }
    const FRestaurantKitchen* Kitchen = nullptr;
    for (const FRestaurantKitchen& Entry : RestaurantKitchens)
    {
        Kitchen = Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(Entry.Tag))) ? &Entry : Kitchen;
    }
    const FPlot* const Plot = !Kitchen ? nullptr : Data.Plots.FindByPredicate([Kitchen](const FPlot& Each) { return Each.Loaded && Each.Place.Name.StartsWith(Kitchen->Level, ESearchCase::IgnoreCase); });
    if (!Plot)
    {
        return false;
    }
    constexpr float WallHeight = 384.0f;
    constexpr float WallWidth = 512.0f;
    const float Floor = Plot->Place.Origin.Z + Kitchen->Floor * WallHeight;
    FBox Fittings;
    FBox Building;
    for (AActor* Actor : GetActorsOf<ABuildingActor>(Data.World, Plot->Loaded))
    {
        const FVector Location = Actor->GetTransform().Translation;
        Building += Location;
        const TArray<FString> ClassWords = Words(Actor->GetClass()->GetName());
        if (Location.Z >= Floor - 1.0f && Location.Z < Floor + WallHeight - 1.0f && ClassWords.Contains(FString(L"kitchen")) && !ClassWords.Contains(FString(L"chair")))
        {
            Fittings += Location;
        }
    }
    // Its level isn't there yet: tried again when the match starts.
    if (!Fittings.IsValid)
    {
        return false;
    }
    FVector BrushOrigin;
    const FVector Brush = BrushExtentOf(Volume, Data.ModelBounds, BrushOrigin);
    const float Yaw = Plot->Place.Yaw + Kitchen->Turn;
    const FVector AlongX = TurnedBy(FVector(Brush.X, 0.0f, 0.0f), Yaw);
    const FVector AlongY = TurnedBy(FVector(0.0f, Brush.Y, 0.0f), Yaw);
    // Over the kitchen. A brush the whole restaurant fits in lies over the building, as far as the kitchen stays a wall's width inside it.
    const auto Toward = [](float From, float To, float Room) { return From + FMath::Clamp(To - From, -FMath::Max(Room, 0.0f), FMath::Max(Room, 0.0f)); };
    const FVector Half = Fittings.GetExtent();
    const FVector Over = Fittings.GetCenter();
    const FVector Middle(Toward(Over.X, Building.GetCenter().X, FMath::Abs(AlongX.X) + FMath::Abs(AlongY.X) - Half.X - WallWidth),
        Toward(Over.Y, Building.GetCenter().Y, FMath::Abs(AlongX.Y) + FMath::Abs(AlongY.Y) - Half.Y - WallWidth), Floor + FMath::Min(Brush.Z, WallHeight));
    Resolved.Places.Add({ Plot->Place.Name, FBox(Middle, Middle), Middle });
    Resolved.Source = FString::Printf(L"its restaurant's kitchen at %s - %s", *Describe(Fittings.Min), *Describe(Fittings.Max));
    Resolved.Yaw = Yaw;
    Resolved.bFromLandmark = true;
    Resolved.bUnscaled = true;
    Resolved.Kind = L"actor classes";
    return true;
}

// 15.50's Athena.Quests.GasStation.CattyCorner and .LazyLake (Quest_S15_W14_VR_Q06, "Drop off a vehicle at the gas station"): round the
// place's fuel pumps. The station's signs stand out on the roads (FindKindInPlace's box over them took half of Catty Corner).
static bool FindGasPumps(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    static constexpr const wchar_t* Family = L"Athena.Quests.GasStation.";
    if (!HasTagUnder(Volume, Family))
    {
        return false;
    }
    const TArray<FString> Segments = TagSegments(Volume->LocationTags.GameplayTags[0].TagName.ToString());
    const TArray<FBox>* const Places = Data.PlacedPlaces.Find(Segments[Segments.Num() - 1].ToLower());
    for (const FActorClass& Class : Data.ActorClasses)
    {
        const bool bPump = Places && ContainsSequence(Class.Words, { L"gas", L"pump" });
        for (int32_t Index = 0; bPump && Index < Class.Locations.Num(); ++Index)
        {
            const FVector& Location = Class.Locations[Index];
            if (Places->ContainsByPredicate([&Location](const FBox& Place) { return Location.X >= Place.Min.X && Location.X <= Place.Max.X && Location.Y >= Place.Min.Y && Location.Y <= Place.Max.Y; }))
            {
                Resolved.Places.Add({ Class.Name, FBox(Location, Location), Location });
            }
        }
    }
    if (Resolved.Places.Num() == 0)
    {
        return false;
    }
    Resolved.Source = L"the place's fuel pumps";
    Resolved.bInPlace = true;
    Resolved.Kind = L"things in a placed volume";
    return true;
}

// 15.50's Athena.Location.Quests.PowerPlantPool (Quest_S15_W13_VR_Q05, "Bathe in the Purple Pool at Steamy Stacks"): the reactor's pool, 3
// walls by 2 and 3 storeys deep round Apollo_PowerPlant_ReactorCore_01. The volume is Steamy Stacks' river's brush scaled down, each axis by
// its own amount, which the saved size doesn't give: the pool with a tile's rim, up to two storeys above the water.
static bool FindReactorPool(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
{
    if (!Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(L"Athena.Location.Quests.PowerPlantPool"))))
    {
        return false;
    }
    for (const FActorClass& Class : Data.ActorClasses)
    {
        if (Class.Locations.Num() == 1 && ContainsSequence(Class.Words, { L"reactor", L"core" }))
        {
            const FVector Core = Class.Locations[0];
            Resolved.Places.Add({ Class.Name, FBox(Core - FVector(1024.0f, 1024.0f, 256.0f), Core + FVector(1024.0f, 1024.0f, 1920.0f)), Core });
            Resolved.Source = FString::Printf(L"the pool round the reactor's core at %s", *Describe(Core));
            Resolved.bExact = true;
            Resolved.Kind = L"actor classes";
            return true;
        }
    }
    return false;
}

static bool FindOwnLevelPlace(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    return Query.Data.HasQuestLocations() && FindInOwnLevel(Query.Volume, Query.Subject, Query.Data, Resolved);
}

static bool FindThingOfItsTag(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    return Query.Data.HasQuestLocations()
        && (FindEndOfPlace(Query.Volume, Query.SubjectWords, Query.Data, Resolved) || FindSameTagActors(Query.Volume, Query.Data, Resolved)
            || FindSentinelHead(Query.Subject, Query.Data, Resolved) || FindQuestMesh(Query.Volume, Query.Data, Resolved)
            || FindQuestRoom(Query.Volume, Query.Data, Resolved) || FindKitsCantina(Query.Volume, Query.Data, Resolved) || FindMysteriousPod(Query.Volume, Query.Data, Resolved) || FindPredatorsApartment(Query.Volume, Query.Data, Resolved)
            || FindSwampHouse(Query.Volume, Query.Data, Resolved) || FindRestaurantKitchen(Query.Volume, Query.Data, Resolved) || FindGasPumps(Query.Volume, Query.Data, Resolved)
            || FindReactorPool(Query.Volume, Query.Data, Resolved));
}

// Season 11's landmarks are its UnnamedPOI volumes (Athena.Location.UnnamedPOI.MountF8).
static bool FindLandmarkPlace(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    const bool bLandmark = Query.Data.bMapPoiData && Query.Volume->LocationTags.GameplayTags.ContainsByPredicate(
        [](const FGameplayTag& Tag) { return Tag.TagName.ToString().StartsWith(L"Athena.Location.UnnamedPOI.", ESearchCase::IgnoreCase); });
    FVector Landmark;
    FString LandmarkSource;
    if (!bLandmark || !FindSeason11Landmark(Query.Volume, Query.Subject, Query.Data, Landmark, LandmarkSource, Resolved.bPivot))
    {
        return false;
    }
    Resolved.Places.Add({ L"Season 11 landmark", FBox(Landmark, Landmark) });
    Resolved.Source = FString::Printf(L"%s at %s", *LandmarkSource, *Describe(Landmark));
    Resolved.bFromLandmark = true;
    Resolved.Kind = L"landmarks";
    return true;
}

// Not for a Season 11 map POI: a colour or a word names props all over the island (12.60's BigBridge.Yellow took the
// yellow mushrooms tagged *.Yellow).
static bool FindTaggedActors(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    const TArray<FPlace>* Tagged = Query.Data.bMapPoiData && IsMapPoi(Query.Volume) ? nullptr : Query.Data.TaggedActors.Find(Query.Subject.Name.ToLower());
    if (!Tagged || Tagged->Num() == 0)
    {
        return false;
    }
    Resolved.Source = FString::Printf(L"actors tagged *.%s", *Query.Subject.Name);
    Resolved.Places = *Tagged;
    Resolved.Kind = L"gameplay tags";
    return true;
}

static bool FindCameraPlace(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    FString CameraSource;
    const FString First = FindCameras(Query.Volume, Query.SubjectWords, Query.Data, Resolved.Cameras, CameraSource);
    if (!Resolved.Cameras.IsValid)
    {
        return false;
    }
    // The cameras are somewhere in their place, not around it: its width is the plots' their middle stands in (6.21:
    // Tilted Towers' Athena_POI_City_001). Their height is kept, the volumes reach far above and below the plots.
    FBox Place = Resolved.Cameras;
    const FVector Middle = Place.GetCenter();
    FBox Held;
    for (const auto& [Plot, PlotWords, Level, Loaded] : Query.Data.Plots)
    {
        if (!IsTerrainTile(Query.Data, Plot) && Middle.X > Plot.Box.Min.X && Middle.X < Plot.Box.Max.X && Middle.Y > Plot.Box.Min.Y && Middle.Y < Plot.Box.Max.Y)
        {
            Held += Plot.Box;
            CameraSource += FString::Printf(L" in %s", *Plot.Name);
        }
    }
    if (Held.IsValid)
    {
        Place = FBox(FVector(Held.Min.X, Held.Min.Y, Place.Min.Z), FVector(Held.Max.X, Held.Max.Y, Place.Max.Z));
    }
    Resolved.Source = CameraSource;
    Resolved.Places.Add({ First, Place });
    Resolved.bFromCameras = true;
    Resolved.Kind = L"arena cameras";
    return true;
}

static bool FindThingOfItsNumber(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    return Query.Data.bMapPoiData && FindNumberedThing(Query.Volume, Query.Subject, Query.Data, Resolved);
}

static bool FindByName(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    return Query.Data.bMapPoiData && Query.SubjectWords.Num() > 0
        && ResolveByName(Query.Volume, Query.Subject, Query.SubjectWords, Query.Data, Query.PlotMargin, Query.OwnMargin, Resolved, Reason);
}

// What nothing names may be a thing in a place another volume has (Athena.Quests.Vault.CattyCorner).
static bool FindThingInPlace(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    FString Tried;
    if (!Query.Data.bMapPoiData || Query.SubjectWords.Num() == 0 || !Query.Subject.Family.IsEmpty() || FindKindInPlace(Query.Volume, Query.Data, Resolved, Tried))
    {
        return Resolved.Places.Num() > 0;
    }
    Reason += Tried;
    return false;
}

static bool FindLevelNames(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    const TArray<FString>& SubjectWords = Query.SubjectWords;
    if (Query.Data.bMapPoiData || SubjectWords.Num() == 0)
    {
        return false;
    }
    // An unnumbered volume whose name has several words takes the plots named by all of them when there are any:
    // 11.00's *power* plots are power towers across the map as well as Steamy Stacks' Apollo_POI_Power_Plant.
    TArray<FPlace> Plots;
    TArray<FPlace> FullyNamed;
    for (const auto& [Plot, PlotWords, Level, Loaded] : Query.Data.Plots)
    {
        if (PlotWords.Contains(SubjectWords[0]))
        {
            Plots.Add(Plot);
            if (Query.Subject.Number == 0 && SubjectWords.Num() > 1 && NamesSubject(PlotWords, SubjectWords))
            {
                FullyNamed.Add(Plot);
            }
        }
    }
    const bool bFullyNamed = FullyNamed.Num() > 0;
    Resolved.Places = Innermost(bFullyNamed ? FullyNamed : Plots);
    if (Resolved.Places.Num() > 0)
    {
        FString Pattern = SubjectWords[0];
        for (int32_t Index = 1; bFullyNamed && Index < SubjectWords.Num(); ++Index)
        {
            Pattern += L"*" + SubjectWords[Index];
        }
        Resolved.Source = FString::Printf(L"plots of levels named *%s*", *Pattern);
        Resolved.Kind = L"level names";
        return true;
    }
    // A named location whose own level has its other word: Paradise Palms' Athena_POI_Palms_001, Flush Factory's
    // Athena_POI_ToiletFactory_001, the Tomato Temple's Athena_POI_Temple_001.
    if (Query.Subject.Number != 0 || SubjectWords.Num() < 2 || !HasTagUnder(Query.Volume, L"Athena.Location.POI."))
    {
        return false;
    }
    const FString& Last = SubjectWords[SubjectWords.Num() - 1];
    for (const auto& [Plot, PlotWords, Level, Loaded] : Query.Data.Plots)
    {
        if (PlotWords.Contains(FString(L"poi")) && PlotWords.Contains(Last))
        {
            Resolved.Places.Add(Plot);
        }
    }
    Resolved.Places = Innermost(Resolved.Places);
    Resolved.Source = FString::Printf(L"plots of levels named *POI*%s*", *Last);
    Resolved.Kind = L"level names";
    return Resolved.Places.Num() > 0;
}

// 15.00's three surface hubs (Athena.Location.UnNamedPOI.SurfaceHubIO.D1): brushes of 80 by 80 by 10 units scaled some 45 times,
// each axis by its own amount, which the one saved size doesn't give. At the mean of the three the box is above the hub's roof, as
// the brush lies below its actor. So each is the box of the plot its map entry stands on, the hub's own level (Apollo_5x9_accessHub_a),
// unless the volume's own scales are known (15.10).
static bool FindSurfaceHub(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    FVector Marked;
    FString MarkedSource;
    bool bPivot = false;
    if (Query.OwnLocation || !HasTagUnder(Query.Volume, L"Athena.Location.UnNamedPOI.SurfaceHubIO.") || !FindQuestIndicatorLocation(Query.Volume, Query.Data, Marked, bPivot, MarkedSource))
    {
        return false;
    }
    const FPlot* Nearest = nullptr;
    float NearestDistance = 10000.0f;
    for (const FPlot& Plot : Query.Data.Plots)
    {
        const FVector Middle = Plot.Place.Box.GetCenter();
        const float Distance = std::hypot(Middle.X - Marked.X, Middle.Y - Marked.Y);
        if (Distance < NearestDistance && ContainsSequence(Plot.Words, { L"access", L"hub" }))
        {
            Nearest = &Plot;
            NearestDistance = Distance;
        }
    }
    if (!Nearest)
    {
        return false;
    }
    Resolved.Places.Add({ Nearest->Place.Name, Nearest->Place.Box, Nearest->Place.Origin });
    Resolved.Source = FString::Printf(L"its hub's plot, by %s at %s", *MarkedSource, *Describe(Marked));
    Resolved.bExact = true;
    Resolved.Kind = L"its own plot";
    return true;
}

// 15.00 on: where the brush's outline holds the plots its tag is on and no other, for a volume no quest data has. Its plots were
// tagged by the volume (FitToPlots), so the outline fits in few spots: the middle one of them. On 15.00 that is the Mandalorian's part
// of the desert, to within 1,000 of its 82,000.
static bool FindWithinPlotTags(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    if (Query.Data.SublevelPlots.Num() == 0 || !Query.Data.Geometry || Query.Volume->LocationTags.Num() != 1)
    {
        return false;
    }
    const FGameplayTag& Tag = Query.Volume->LocationTags.GameplayTags[0];
    FBox Holds;
    for (const FMapPlot& Plot : Query.Data.SublevelPlots)
    {
        if (Plot.Tags->GameplayTags.Contains(Tag))
        {
            Holds += Plot.Location;
        }
    }
    FVector Origin;
    const FVector Extent = BrushExtentOf(Query.Volume, Query.Data.ModelBounds, Origin);
    const FVector Scale = BrushScaleOf(Query.Volume, Extent);
    // A few plots close together leave it anywhere round them.
    if (!Holds.IsValid || Holds.GetExtent().X < Extent.X * Scale.X * 0.4f || Holds.GetExtent().Y < Extent.Y * Scale.Y * 0.4f)
    {
        return false;
    }
    TArray<TArray<FVector>> Faces = FootprintOf(reinterpret_cast<const UObject*>(static_cast<UModel*>(Query.Volume->Brush)), *Query.Data.Geometry, Query.Data.ModelBounds);
    FBox Outline;
    for (TArray<FVector>& Face : Faces)
    {
        for (FVector& Point : Face)
        {
            Point = ScaledBy(Point, Scale);
            Outline += Point;
        }
    }
    if (!Outline.IsValid)
    {
        return false;
    }
    // The faces of a brush are convex: a point is inside one when it is on the same side of all its edges.
    const auto IsInside = [&Faces](float X, float Y)
    {
        return Faces.ContainsByPredicate([X, Y](const TArray<FVector>& Face)
        {
            bool bLeft = false;
            bool bRight = false;
            for (int32_t Index = 0; Index < Face.Num(); ++Index)
            {
                const FVector& From = Face[Index];
                const FVector& To = Face[(Index + 1) % Face.Num()];
                const float Side = (To.X - From.X) * (Y - From.Y) - (To.Y - From.Y) * (X - From.X);
                bLeft |= Side > 0.0f;
                bRight |= Side < 0.0f;
            }
            return !(bLeft && bRight);
        });
    };
    // Epic's volumes stand on the editor's grid, the plots on 512 of it.
    constexpr float Step = 512.0f;
    TArray<FVector> Spots;
    FVector Sum;
    for (float X = Holds.Max.X - Outline.Max.X; X <= Holds.Min.X - Outline.Min.X; X += Step)
    {
        for (float Y = Holds.Max.Y - Outline.Max.Y; Y <= Holds.Min.Y - Outline.Min.Y; Y += Step)
        {
            const bool bFits = !Query.Data.SublevelPlots.ContainsByPredicate([&](const FMapPlot& Plot)
            {
                return IsInside(Plot.Location.X - X, Plot.Location.Y - Y) != Plot.Tags->GameplayTags.Contains(Tag);
            });
            if (bFits)
            {
                Spots.Add(FVector(X, Y, Holds.Min.Z));
                Sum = Sum + Spots[Spots.Num() - 1];
            }
        }
    }
    if (Spots.Num() == 0)
    {
        return false;
    }
    const FVector Middle = Sum * (1.0f / Spots.Num());
    FVector Best = Spots[0];
    for (const FVector& Spot : Spots)
    {
        Best = (Spot - Middle).SizeSquared() < (Best - Middle).SizeSquared() ? Spot : Best;
    }
    Resolved.Places.Add({ L"plot tags", FBox(Best, Best), Best });
    Resolved.Source = FString::Printf(L"the plots tagged %s, which its outline holds at %d spots round %s", *Tag.TagName.ToString(), Spots.Num(), *Describe(Best));
    Resolved.bFromLandmark = true;
    Resolved.bPivot = true;
    Resolved.Kind = L"its outline round its plots";
    return true;
}

// 15.00's characters are listed by the places they are met at (UFortTandemCharacterData::POILocations), and one who stands a little
// outside a place has a small volume of its own there, named for that place: Athena.Location.POI.Tandem.PleasantPark is round Dummy,
// 35 m east of Pleasant Park. A character stands on a patrol path tagged Athena.AI.SpawnLocation.Tandem.<name>, so the volume is
// round the path nearest to the place it names of those in no place. On 15.00 that is a character listing the volume's tag for each of
// the nine, and the one of them the quest location table has (PretzelRestaurant_P) stands there. No other source: the place's own plots
// aren't where the character is.
static bool FindCharacterPlace(const FPlaceQuery& Query, FResolved& Resolved, FString& Reason)
{
    static const FString CharacterPart = L".Tandem.";
    const FString TagName = Query.Volume->LocationTags.Num() > 0 ? Query.Volume->LocationTags.GameplayTags[0].TagName.ToString() : FString();
    const int32_t Part = TagName.Find(*CharacterPart, ESearchCase::CaseSensitive);
    if (Part < 0 || !TagName.StartsWith(L"Athena.Location.", ESearchCase::CaseSensitive))
    {
        return false;
    }
    Resolved.Kind = L"its character's path";
    if (!AFortAthenaPatrolPath::StaticClass() || !AFortAthenaPatrolPath::HasGameplayTags())
    {
        Reason = L"the build's patrol paths have no tags";
        return true;
    }
    // 16.00 names the volume for its character (FortPoiVolume_UnNamed_Tandem_Cole, FortAthenaPatrolPath_Tandem_Cole), and gives two or
    // three characters of one place the same tag (Athena.Location.POI.Tandem.PowerPlant).
    static const FString NamePart = L"_Tandem_";
    const FString VolumeName = Query.Volume->GetName();
    const int32_t NameAt = VolumeName.Find(*NamePart, ESearchCase::CaseSensitive);
    const FString PathName = NameAt < 0 ? FString() : L"FortAthenaPatrolPath" + VolumeName.Mid(NameAt);
    for (AActor* Path : NameAt < 0 ? TArray<AActor*>() : GetActorsOf<AFortAthenaPatrolPath>(Query.Data.World, Query.Data.OnlyLevel))
    {
        if (Path && Path->GetName().Equals(PathName, ESearchCase::IgnoreCase))
        {
            const FVector Location = Path->GetTransform().Translation;
            Resolved.Places.Add({ Path->GetName(), FBox(Location, Location), Location });
            Resolved.Source = FString::Printf(L"the patrol path of the character it is named for, %s at %s", *Path->GetName(), *Describe(Location));
            Resolved.bFromLandmark = true;
            return true;
        }
    }
    const TArray<FBox>* const Named = Query.Data.PlacedPlaces.Find(TagName.Mid(Part + CharacterPart.Len()).ToLower());
    // 15.10's five Snowmando volumes are named for him, not for a place (Athena.Location.UnNamedPOI.Tandem.Snomando): one round
    // each of his five paths, by the turn of their names. Those paths have no tags; the point providers they are given out by do.
    const TArray<const AFortPoiVolume*>* const Same = Named ? nullptr : Query.Data.SameTag.Find(Query.Volume->LocationTags.GameplayTags[0].TagName);
    if (Same)
    {
        const FGameplayTag OwnTag(FName(*(L"Athena.AI.SpawnLocation.Tandem." + TagName.Mid(Part + CharacterPart.Len()))));
        TArray<const AActor*> Own;
        for (AActor* Path : GetActorsOf<AFortAthenaPatrolPath>(Query.Data.World, Query.Data.OnlyLevel))
        {
            if (Path && static_cast<AFortAthenaPatrolPath*>(Path)->GameplayTags.GameplayTags.Contains(OwnTag))
            {
                Own.Add(Path);
            }
        }
        if (!Own.Num() && AFortAthenaPatrolPathPointProvider::IsAvailable())
        {
            for (AActor* Actor : GetActorsOf<AFortAthenaPatrolPathPointProvider>(Query.Data.World, Query.Data.OnlyLevel))
            {
                AFortAthenaPatrolPathPointProvider* const Provider = static_cast<AFortAthenaPatrolPathPointProvider*>(Actor);
                if (Provider && Provider->AssociatedPatrolPath && Provider->FiltersTags.GameplayTags.Contains(OwnTag))
                {
                    Own.AddUnique(Provider->AssociatedPatrolPath);
                }
            }
        }
        const int32_t Turn = Same->Find(Query.Volume);
        if (Own.Num() == Same->Num() && Turn >= 0)
        {
            Sort(Own.GetData(), Own.Num(), [](const AActor& A, const AActor& B) { return FCString::Strcmp(*A.GetName(), *B.GetName()) < 0; });
            const FVector Location = const_cast<AActor*>(Own[Turn])->GetTransform().Translation;
            Resolved.Places.Add({ Own[Turn]->GetName(), FBox(Location, Location), Location });
            Resolved.Source = FString::Printf(L"its character's own patrol path %s at %s", *Own[Turn]->GetName(), *Describe(Location));
            Resolved.bFromLandmark = true;
            return true;
        }
    }
    if (!Named)
    {
        Reason = L"the place its character is met near isn't placed";
        return true;
    }
    const auto DistanceTo = [](const FBox& Box, const FVector& Point)
    {
        return std::hypot(FMath::Max(FMath::Max(Box.Min.X - Point.X, Point.X - Box.Max.X), 0.0f), FMath::Max(FMath::Max(Box.Min.Y - Point.Y, Point.Y - Box.Max.Y), 0.0f));
    };
    TArray<FBox> Places;
    TArray<FString> NamedPaths;
    for (AActor* Actor : GetActorsOf<AFortPoiVolume>(Query.Data.World, Query.Data.OnlyLevel))
    {
        const AFortPoiVolume* const Volume = static_cast<const AFortPoiVolume*>(Actor);
        const FString OtherName = Volume ? Volume->GetName() : FString();
        const int32_t OtherAt = OtherName.Find(*NamePart, ESearchCase::CaseSensitive);
        if (OtherAt >= 0)
        {
            NamedPaths.Add(L"FortAthenaPatrolPath" + OtherName.Mid(OtherAt));
        }
        const FBox Box = Volume && IsMapPoi(Volume) && !Volume->DescribeLocationTags().Contains(*CharacterPart) ? Volume->GetShapeBox() : FBox();
        if (Box.IsValid)
        {
            Places.Add(Box);
        }
    }
    const AActor* Nearest = nullptr;
    float NearestDistance = 25000.0f;
    for (AActor* Path : GetActorsOf<AFortAthenaPatrolPath>(Query.Data.World, Query.Data.OnlyLevel))
    {
        if (!Path || !static_cast<AFortAthenaPatrolPath*>(Path)->GameplayTags.GameplayTags.ContainsByPredicate([](const FGameplayTag& Tag) { return Tag.TagName.ToString().StartsWith(L"Athena.AI.SpawnLocation.Tandem.", ESearchCase::CaseSensitive); }))
        {
            continue;
        }
        const FString Name = Path->GetName();
        if (NamedPaths.ContainsByPredicate([&Name](const FString& Own) { return Own.Equals(Name, ESearchCase::IgnoreCase); }))
        {
            continue;
        }
        const FVector Location = Path->GetTransform().Translation;
        const float Distance = DistanceTo((*Named)[0], Location);
        if (Distance < NearestDistance && !Places.ContainsByPredicate([&](const FBox& Box) { return DistanceTo(Box, Location) == 0.0f; }))
        {
            Nearest = Path;
            NearestDistance = Distance;
        }
    }
    if (!Nearest)
    {
        Reason = L"no character's patrol path is near the place it names";
        return true;
    }
    const FVector Location = const_cast<AActor*>(Nearest)->GetTransform().Translation;
    Resolved.Places.Add({ Nearest->GetName(), FBox(Location, Location), Location });
    Resolved.Source = FString::Printf(L"its character's patrol path %s at %s", *Nearest->GetName(), *Describe(Location));
    Resolved.bFromLandmark = true;
    return true;
}

// Where a volume's place can come from, the most exact first. What the running build says itself comes before what 12.61
// said, and that before what a rule works out from names. A new build needs nothing here while Epic keeps the data: its
// first boot's "POI: this build's locations" line (LogLocations) names the volumes that stand by a rule or not at all.
static const FPlaceSource PlaceSources[] =
{
    { &FindPlotTags, EPlaceTrust::BuildsOwn },
    { &FindSurfaceHub, EPlaceTrust::BuildsOwn },
    { &FindQuestIndicatorPlace, EPlaceTrust::BuildsOwn },
    { &FindSeason12Place, EPlaceTrust::Season12 },
    { &FindWithinPlotTags, EPlaceTrust::BuildsOwn },
    { &FindCharacterPlace, EPlaceTrust::BuildsOwn },
    { &FindOwnLevelPlace, EPlaceTrust::BuildsOwn },
    { &FindGrownSeason12Place, EPlaceTrust::WorkedOut },
    { &FindThingOfItsTag, EPlaceTrust::WorkedOut },
    { &FindLandmarkPlace, EPlaceTrust::WorkedOut },
    { &FindTaggedActors, EPlaceTrust::BuildsOwn, true },
    { &FindCameraPlace, EPlaceTrust::WorkedOut, true },
    { &FindThingOfItsNumber, EPlaceTrust::BuildsOwn },
    { &FindByName, EPlaceTrust::WorkedOut },
    { &FindThingInPlace, EPlaceTrust::WorkedOut },
    { &FindLevelNames, EPlaceTrust::WorkedOut, true },
    { &FindBiomePlotTags, EPlaceTrust::BuildsOwn },
};

// Finds where the data puts a volume, or says why it can't (Reason).
static FResolved Resolve(const AFortPoiVolume* Volume, const FSubject& Subject, const FWorldData& Data, const FVector* OwnLocation, bool bOwnGrown, float PlotMargin, float OwnMargin, FString& Reason)
{
    TArray<FString> SubjectWords = Words(Subject.Name);
    // TheBlock is named for its block: "the" names 8.x's and 9.x's TheFarmstead plots, across the island from it.
    if (SubjectWords.Num() > 1 && SubjectWords[0] == L"the")
    {
        SubjectWords.RemoveAt(0);
    }
    const bool bNameFirst = !Data.bMapPoiData && HasTagUnder(Volume, L"Athena.Location.Biome.");
    const FPlaceQuery Query{ Volume, Subject, Data, OwnLocation, bOwnGrown, PlotMargin, OwnMargin, SubjectWords, bNameFirst };

    FResolved Resolved;
    const FPlaceSource* Found = nullptr;
    for (const FPlaceSource& Source : PlaceSources)
    {
        if (Source.Find(Query, Resolved, Reason))
        {
            Found = &Source;
            break;
        }
    }
    if (!Found)
    {
        if (!Data.bMapPoiData || SubjectWords.Num() == 0)
        {
            Reason = FString::Printf(L"no actor tagged *.%s, no arena camera named %s and no streamed level named *%s*", *Subject.Name, *Subject.Name, SubjectWords.Num() == 0 ? *Subject.Name : *SubjectWords[0]);
        }
        return Resolved;
    }
    Resolved.Trust = Found->Trust;
    if (Found->bWholeSet && Subject.Number > 0)
    {
        SortByPosition(Resolved.Places);
        if (Subject.Number > Resolved.Places.Num())
        {
            Reason = FString::Printf(L"number %d but the %s give only %d places", Subject.Number, *Resolved.Source, Resolved.Places.Num());
            Resolved.Places.Empty();
            return Resolved;
        }
        const int32_t Count = Resolved.Places.Num();
        FPlace Numbered = Resolved.Places[Subject.Number - 1];
        Resolved.Places.Empty();
        Resolved.Places.Add(Numbered);
        Resolved.Source += FString::Printf(L", no. %d of %d by position", Subject.Number, Count);
    }
    return Resolved;
}

namespace
{
    // Where 12.61's own server level (its server assets' Apollo_LocationVolumes) has a volume.
    struct FSeason12Transform
    {
        const wchar_t* Tag;
        // The brush it goes with: its bounds, and the size the volume was saved with (0: any, and Scale only gives the
        // proportions).
        FVector BrushExtent;
        float SavedSize;
        // Whether Location is used. The build's own data has the other volumes' (the quest location table), and where both
        // have one, IsQuestLocationAstray says which.
        bool bLocation;
        FVector Location;
        float Yaw;
        FVector Scale;
        // The volume, where two have the same tag and brush.
        const wchar_t* Name = nullptr;
    };
}

// The transforms nothing in the client build gives, from 12.61. The cook takes them with the brush component, and what is left
// doesn't tell: the discovery mask fits Slurpy Swamp as well either way and has no region for the quest and biome volumes,
// the saved size is one number for three axes, and the signs don't say which number is theirs nor where the volume lies from
// them. 13.00 and 13.20 have the same brushes at the same saved sizes, and the signs and bridges these stand by are where
// 12.60 had them. Used only for a brush that still is 12.61's (FindSeason12Transform), at 12.61's size or, a quest volume, larger
// (HasGrownSinceSeason12). That Epic didn't move one without changing its size can't be seen: the starter island was
// rebuilt for 13.00 (its warmup starts all stand inside the volume still), and Biome.Coastal is the shore from before the
// flood. The two slurp vats' actors are where 12.60 had them, but 13.x has them in the factory's inside
// (Apollo_16x16_SwampFactory_Wet_Int_b), a streamed level: at a 13.00 match's start FindSameTagActors didn't find the two, and
// both volumes went to the garbage island's Apollo_3x3_GarbageSlurp).
// The named places' rows are for 12.50 and 12.60, whose table only marks them on the challenge map (IsOnlyMarked).
static const FSeason12Transform Season12Transforms[] =
{
    { L"Athena.Location.POI.SlurpySwamp", FVector(13104.0f, 9808.0f, 10000.0f), 1471647700.0f, true, FVector(-65536.0f, -47680.0f, 0.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.DirtyDocks", FVector(15328.0f, 12128.0f, 4095.9998f), 1595252700.0f, true, FVector(13568.0f, 113920.0f, -1024.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.FrenzyFarm", FVector(19320.0f, 16440.0f, 10000.0f), 2974144000.0f, true, FVector(29952.0f, 45056.0f, 512.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.LazyLake", FVector(14036.0f, 16212.0f, 10000.0f), 2239352800.0f, true, FVector(-48384.0f, 53184.0f, 4352.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.MountainMeadow", FVector(12468.0f, 11316.0f, 10000.0f), 1534011500.0f, true, FVector(-88320.0f, 25856.0f, 3584.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.RetailRow", FVector(8800.0f, 14016.0f, 5570.0f), 1219652600.0f, true, FVector(-39040.0f, 89984.0f, 5376.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.RiskyReels", FVector(5920.0005f, 6304.001f, 5000.0f), 399147260.0f, true, FVector(31768.0f, 10888.0f, -832.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.PowerPlant", FVector(12368.0f, 12656.0f, 12500.0f), 1877567000.0f, true, FVector(82880.0f, 96064.0f, -1088.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.SunnyShores", FVector(12767.998f, 16768.0f, 4416.0f), 1991692800.0f, true, FVector(35136.0f, -84992.0f, -1280.0f), 0.0f, FVector(1.1f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.WeepingWoods", FVector(15184.0f, 18096.0f, 10000.0f), 2632076300.0f, true, FVector(-29696.0f, -36096.0f, 0.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.SpyBase.HQ", FVector(8870.0f, 7126.001f, 5000.0f), 617827140.0f, true, FVector(6976.0f, 5312.0f, -832.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.SpyBase.MountainBase", FVector(9984.0f, 12288.0f, 6016.0f), 1147469800.0f, true, FVector(-15360.0f, 111104.0f, -3584.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.SpyBase.OilRig", FVector(6400.0f, 6656.0f, 3712.0f), 396165120.0f, true, FVector(-78336.0f, -84480.0f, -4096.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.SpyBase.Shark", FVector(9472.0f, 7168.0f, 3200.0f), 605356000.0f, true, FVector(112640.0f, -82944.0f, -3584.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.UnnamedPOI.UnderGroundSoccer", FVector(14240.0f, 12192.0f, 3648.0f), 76795980.0f, true, FVector(58183.0f, -17510.0f, -4045.0f), 0.0f, FVector(0.25f, 0.1875f, 0.3125f) },
    { L"Athena.Location.UnnamedPOI.SwampVille", FVector(6260.001f, 4500.0024f, 5000.0f), 337751360.0f, false, FVector(0.0f, 0.0f, 0.0f), -180.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.UnnamedPOI.SpyObstacleCourse", FVector(100.0f, 100.0f, 100.0f), 0.0f, false, FVector(0.0f, 0.0f, 0.0f), 0.0f, FVector(21.1875f, 18.1875f, 85.3125f) },
    // 12.61's row for it is 60,000 from the pipe man, among a few trees; its volume stands on him.
    { L"Athena.Location.UnnamedPOI.PipePerson", FVector(2500.0f, 2500.0f, 5000.0f), 150000000.0f, true, FVector(-108032.0f, -23552.0f, 1024.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.UnnamedPOI.UndergroundRadioStation", FVector(4000.0f, 4000.0f, 6950.0f), 12688682.0f, false, FVector(0.0f, 0.0f, 0.0f), 0.0f, FVector(0.3125f, 0.3125f, 0.03125f) },
    { L"Athena.Quests.Location.Under.BigBridgeBlue", FVector(100.0f, 100.0f, 100.0f), 75560000.0f, true, FVector(67320.0f, 16228.0f, -3320.0f), 0.0f, FVector(8.0f, 40.0f, 15.0f) },
    { L"Athena.Quests.Location.Under.BigBridgePurple", FVector(2400.0f, 850.0f, 700.0f), 27890000.0f, true, FVector(-48380.0f, -40796.0f, -3476.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.Under.BigBridgeRed", FVector(100.0f, 100.0f, 100.0f), 74440000.0f, true, FVector(35075.4f, -24850.875f, -3229.5425f), -90.0f, FVector(6.0f, 40.0f, 15.0f) },
    { L"Athena.Location.Biome.Coastal", FVector(85087.36f, 7125.1836f, 74.95413f), 107488440000.0f, true, FVector(-44218.996f, -64664.88f, 7426.0f), -5.625f, FVector(1.0f, 17.40625f, 153.9375f) },
    { L"Athena.Location.Biome.Farmland", FVector(30240.002f, 41504.0f, 10000.0f), 10948158000.0f, true, FVector(35328.0f, 43520.0f, 4096.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.Biome.Forest", FVector(22319.252f, 30077.52f, 10000.0f), 6011224000.0f, true, FVector(-27840.0f, -37184.0f, 4224.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.Biome.Mountain", FVector(51083.2f, 74768.0f, 10000.0f), 33198990000.0f, true, FVector(-93376.0f, -8512.0f, 4224.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    // Not 12.61's: 14.00 brought this second mountain volume with a tag and a challenge map entry of its own (POI.MountainFishing), and
    // 14.10 gave it the mountains' tag and took the entry out. The brush and its size are the same, so it stands where 14.00's entry has it.
    { L"Athena.Location.Biome.Mountain", FVector(50118.0f, 66512.0f, 14706.0f), 28607703000.0f, true, FVector(-84316.0f, 53680.0f, 17608.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_BIOME_MountainFishing" },
    { L"Athena.Location.Biome.StarterIsland", FVector(21000.0f, 21000.0f, 7500.0f), 3753000000.0f, true, FVector(178684.0f, -173296.0f, -320.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.Biome.Swamp", FVector(32570.846f, 43180.492f, 10000.0f), 12101659000.0f, true, FVector(-65792.0f, -45824.0f, 4236.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.NoSwimming.01", FVector(2560.0f, 2560.0f, 2560.0f), 57108760.0f, true, FVector(-126567.734f, 80380.2f, -3366.3135f), -30.0f, FVector(0.5f, 1.0f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.02", FVector(2560.0f, 2560.0f, 2560.0f), 60222530.0f, true, FVector(-68949.58f, 127963.0f, -3434.003f), -50.0f, FVector(0.5f, 1.0f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.03", FVector(2560.0f, 2560.0f, 2560.0f), 34406480.0f, true, FVector(-73981.58f, 126475.0f, -3434.003f), -90.0f, FVector(0.5f, 1.0f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.04", FVector(2560.0f, 2560.0f, 2560.0f), 34406400.0f, true, FVector(35665.5f, 83453.92f, -3575.1458f), 90.0f, FVector(0.5f, 1.0f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.05", FVector(2560.0f, 2560.0f, 2560.0f), 26096820.0f, true, FVector(-67101.414f, 2194.7344f, 387.9978f), -30.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.06", FVector(2560.0f, 2560.0f, 2560.0f), 26096692.0f, true, FVector(-72421.414f, 2322.7344f, 195.9978f), -60.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.07", FVector(2560.0f, 2560.0f, 2560.0f), 14745600.0f, true, FVector(-25523.527f, 28083.004f, -2056.8643f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.08", FVector(2560.0f, 2560.0f, 2560.0f), 14745600.0f, true, FVector(-25387.527f, 31883.004f, 2583.1357f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.NoSwimming.09", FVector(2560.0f, 2560.0f, 2560.0f), 60222530.0f, true, FVector(-91029.44f, 109160.39f, -3590.1387f), 50.0f, FVector(1.0f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.NoFishing.00", FVector(2250.0f, 1900.0f, 2560.0f), 25498400.0f, true, FVector(-36656.0f, 76612.0f, 3904.0f), 90.0f, FVector(1.0f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.NoFishing.01", FVector(4400.0f, 750.0f, 500.0f), 80690000.0f, true, FVector(67284.0f, 16120.0f, -1264.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.NoFishing.02", FVector(2400.0f, 850.0f, 700.0f), 27890000.0f, true, FVector(-48384.0f, -40800.0f, -2064.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.NoFishing.03", FVector(1000.0f, 500.0f, 700.0f), 6960000.0f, true, FVector(-70680.0f, -52148.0f, -2760.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.NoFishing.04", FVector(1000.0f, 500.0f, 700.0f), 6960000.0f, true, FVector(-66556.0f, -58284.0f, -3164.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.NoFishing.05", FVector(1000.0f, 600.0f, 700.0f), 7400000.0f, true, FVector(-56564.0f, -45100.0f, -3216.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.BusStop.01", FVector(2560.0f, 2560.0f, 2560.0f), 14745600.0f, true, FVector(-82920.0f, 56286.0f, 3081.0f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.BusStop.02", FVector(2000.0f, 2560.0f, 2560.0f), 12192000.0f, true, FVector(-86406.0f, 17892.0f, 1544.0f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.BusStop.03", FVector(2560.0f, 2560.0f, 2560.0f), 14745600.0f, true, FVector(54799.0f, -21002.0f, -2305.0f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.BusStop.04", FVector(2560.0f, 2560.0f, 2560.0f), 14745600.0f, true, FVector(-60922.0f, -50167.0f, -3064.0f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.BusStop.05", FVector(2560.0f, 2560.0f, 2560.0f), 14745600.0f, true, FVector(30532.0f, -64006.0f, -3243.0f), 0.0f, FVector(0.5f, 0.5f, 0.25f) },
    { L"Athena.Quests.Location.SlurpVat", FVector(300.0f, 300.0f, 100.0f), 760000.0f, true, FVector(-63224.0f, -42760.0f, -2924.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_Quests_SlurpVat" },
    { L"Athena.Quests.Location.SlurpVat", FVector(300.0f, 300.0f, 100.0f), 760000.0f, true, FVector(-62252.0f, -42760.0f, -2924.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_Quests_SlurpVat2" },
};

// The same from 14.60's server level, for 15.00: volumes whose brush, saved size and (15.00's quest location table) place are
// 14.60's, but whose scale isn't one number for all three axes. The plots of the bridges, the gorge and GHOST House carry their tags in
// 15.00 as well, so none of them moved. Without these the boxes under the bridges are cubes that share a fifth of Epic's.
// The farmland's brush was drawn again for 15.00, with no place of its own in the build's data. The four other volumes drawn again kept
// their actor's place (the challenge map's entries), and at 14.60's place its outline holds 11 of its 12 plots, the last one 243 outside.
static const FSeason12Transform Season14Transforms[] =
{
    { L"Athena.Quests.Location.Under.BigBridgeGreen", FVector(100.0f, 100.0f, 100.0f), 74440000.0f, false, FVector(0.0f, 0.0f, 0.0f), -90.0f, FVector(6.0f, 40.0f, 15.0f) },
    { L"Athena.Quests.Location.Under.BigBridgeYellow", FVector(100.0f, 100.0f, 100.0f), 75050000.0f, false, FVector(0.0f, 0.0f, 0.0f), 0.0f, FVector(6.0f, 40.0f, 15.5f) },
    { L"Athena.Location.UnnamedPOI.WaterfallGorge", FVector(4744.0005f, 5736.001f, 7500.0f), 1130135800.0f, false, FVector(0.0f, 0.0f, 0.0f), 0.0f, FVector(1.0f, 1.0f, 2.00943f) },
    { L"Athena.Location.UnnamedPOI.SpyObstacleCourse", FVector(100.0f, 100.0f, 100.0f), 352128900.0f, false, FVector(0.0f, 0.0f, 0.0f), 0.0f, FVector(30.0f, 25.0f, 85.3125f) },
    { L"Athena.Quests.Location.NoSwimming.07", FVector(2560.0f, 2560.0f, 2560.0f), 66461790.0f, true, FVector(-25523.527f, 28083.004f, -2056.8643f), 0.0f, FVector(1.0196271f, 1.0065011f, 0.69471705f) },
    { L"Athena.Location.Biome.Farmland", FVector(18046.0f, 20386.002f, 10000.0f), 3364988400.0f, true, FVector(35328.0f, 43520.0f, 4096.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
};

// The same from 15.10's server level: the volumes the rules find no place for, or one that shares little with Epic's. A streamed level's own
// plot has its volume beside the tree or the character, not in the plot's middle; the dances and Doom's vault are Season 14's, whose things are
// gone; and the surface hubs' and the Viking ship's scales aren't one number for all three axes (the ship's place is the build's own).
static const FSeason12Transform Snowdown2020Transforms[] =
{
    { L"Athena.Location.POI.Tandem.PleasantPark", FVector(1024.0f, 1024.0f, 1024.0f), 12582912.0f, true, FVector(83932.0f, -15420.0f, -1060.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.POI.Tandem.RetailRow", FVector(1596.0f, 1280.0f, 1024.0f), 20936768.0f, true, FVector(-23108.0f, 91484.0f, 7848.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_UnNamed_RetailRow_Tandem" },
    { L"Athena.Location.POI.Tandem.WeepingWoods", FVector(1596.0f, 1596.0f, 1024.0f), 24572032.0f, true, FVector(-45496.0f, -48836.0f, -2496.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.Quest.EmpBox", FVector(1024.0f, 1024.0f, 512.0f), 9437184.0f, true, FVector(31216.0f, 39196.0f, -256.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.Quest.SmokeStack.Bottom", FVector(2200.0002f, 2200.0005f, 5000.0f), 138720000.0f, true, FVector(79920.6f, 100843.9f, -4881.6f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_Quest_SmokeStack_Bottom_02" },
    { L"Athena.Location.Quest.SmokeStack.Bottom", FVector(2200.0002f, 2200.0005f, 5000.0f), 138720000.0f, true, FVector(88563.1f, 96750.6f, -4881.7f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_Quest_SmokeStack_Bottom_01" },
    { L"Athena.Location.UnNamedPOI.ArenaFloor03", FVector(3719.3684f, 4298.3154f, 2000.0f), 61992700.0f, true, FVector(32628.2f, 41525.8f, -88.0f), 0.0f, FVector(0.74f, 0.47f, 0.98f) },
    { L"Athena.Location.UnNamedPOI.CarMan", FVector(2000.0002f, 2000.0002f, 7500.0f), 257000000.0f, true, FVector(32480.0f, 124864.0f, -6752.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.UnNamedPOI.Outpost.Alpha", FVector(3000.0005f, 3070.4004f, 2500.0f), 53792750.0f, true, FVector(58164.0f, 111440.0f, -2296.0f), 0.0f, FVector(0.625f, 0.625f, 1.0f) },
    { L"Athena.Location.UnNamedPOI.Outpost.Delta", FVector(3000.0005f, 3000.0005f, 12500.0f), 653125000.0f, true, FVector(-83008.0f, 85656.0f, 9344.0f), -90.0f, FVector(0.625f, 0.625f, 1.0f) },
    { L"Athena.Location.UnNamedPOI.Tandem.PowerDam", FVector(1596.0f, 1280.0f, 1024.0f), 20936774.0f, true, FVector(-88296.0f, -6232.0f, 2392.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.UnNamedPOI.Tandem.RadioStation", FVector(1024.0f, 1024.0f, 1024.0f), 12582912.0f, true, FVector(87356.0f, 40360.0f, 2384.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.HolidayTree.DirtyDocks", FVector(750.0f, 750.0f, 750.0f), 6750000.0f, true, FVector(19800.0f, 110120.0f, -1136.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.HolidayTree.FrenzyFarm", FVector(750.0f, 750.0f, 750.0f), 6750000.0f, true, FVector(61864.0f, 50296.0f, -672.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.HolidayTree.HollyHedges", FVector(750.0f, 750.0f, 750.0f), 6750000.0f, true, FVector(-6712.0f, -79600.0f, -1016.0f), -90.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.HolidayTree.MistyMeadows", FVector(750.0f, 750.0f, 750.0f), 6750000.0f, true, FVector(-85968.0f, 28008.0f, 1728.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.HolidayTree.PleasantPark", FVector(750.0f, 750.0f, 750.0f), 6750006.0f, true, FVector(63232.0f, -18320.0f, -1568.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Location.TomatoShrine", FVector(250.0f, 500.0f, 150.0f), 1340000.0f, true, FVector(51693.0f, 54042.0f, -177.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_Quest_TomatoShrine_PizzaPit" },
    { L"Athena.Quests.Location.TomatoShrine", FVector(500.0f, 500.0f, 150.0f), 2090000.0f, true, FVector(-98857.0f, -17577.0f, 202.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_Quest_TomatoShrine_PizzaTruck" },
    { L"Athena.Quests.SentDance.01", FVector(210.0f, 210.0f, 210.0f), 529200.0f, true, FVector(-31180.0f, 11384.0f, 6700.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.SentDance.03", FVector(210.0f, 210.0f, 210.0f), 529200.0f, true, FVector(-32088.0f, 19684.0f, 6300.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.SentDance.04", FVector(210.0f, 210.0f, 210.0f), 876643.7f, true, FVector(-40284.0f, 18888.0f, 4892.0f), 40.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Vault.DoomsDomain", FVector(727.0012f, 741.33936f, 202.34149f), 4476223.5f, true, FVector(55296.0f, -16384.0f, -3264.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Quests.Wasabi.HeadActivate", FVector(300.0f, 300.0f, 300.0f), 1227512.0f, true, FVector(-36597.6f, 22664.6f, 6398.0f), -5.911f, FVector(1.0f, 1.0f, 1.0f) },
    { L"Athena.Location.UnNamedPOI.SurfaceHubIO.D1", FVector(42.4f, 41.120018f, 4.7267456f), 27148564.0f, true, FVector(96204.0f, -30414.0f, 2371.0f), 0.0f, FVector(30.0f, 25.0f, 85.3125f) },
    { L"Athena.Location.UnNamedPOI.SurfaceHubIO.E6", FVector(38.13334f, 36.00001f, 4.7267456f), 20209880.0f, true, FVector(-40884.0f, 6066.0f, 5955.0f), 0.0f, FVector(30.0f, 25.0f, 85.3125f) },
    { L"Athena.Location.UnNamedPOI.SurfaceHubIO.F4", FVector(38.13333f, 36.000015f, 4.7267456f), 23731876.0f, true, FVector(28748.0f, 41394.0f, 579.0f), 0.0f, FVector(30.0f, 25.0f, 85.3125f) },
    { L"Athena.Location.UnNamedPOI.VikingShip", FVector(10144.0f, 9916.0f, 3648.0f), 123870540.0f, false, FVector(0.0f, 0.0f, 0.0f), 0.0f, FVector(0.2630092f, 0.3274298f, 1.0f) },
};

// 15.20's second and third volume of Steamy Stacks' river (Quest_S15_W6_VR_Q06's fish). Not Epic's transforms, worked out: the saved size is
// the box's diagonal, which a turn alone changes, so the third stands turned 90 and the second 40 or 50, unscaled. So turned they cover the two
// stretches of the river (Apollo_Waterbody_River_Wide_West3's spline) that lead to the first one's.
static const FSeason12Transform Winter2021Transforms[] =
{
    { RiverTag, FVector(5350.0f, 15000.0f, 5000.0f), 1746736100.0f, true, FVector(57500.0f, 85500.0f, -2308.0f), -40.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_UnNamed_PowerPlantRiver_Quest2" },
    { RiverTag, FVector(5350.0f, 15000.0f, 5000.0f), 1114492300.0f, true, FVector(39000.0f, 79000.0f, -2308.0f), 90.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_UnNamed_PowerPlantRiver_Quest3" },
};

// Whether a quest volume with 12.61's brush was saved larger than there. 13.20 did that to NoSwimming.07 when it became
// Athena.Quests.Location.WaterfallGorge.Bottom too, where Quest_S13_Style_SandCastle_02's dive ends: a player has five seconds
// from the top (GE_Quest_S13_Sandcastle_Gorge). Round 12.61's middle, and as flat as there, it reaches the foot of the fall
// (the cliff Apollo_9x12_Waterfall_a); round its No Swimming sign it didn't. The new shape can't be read: the size is one number
// for three axes, and no round scales give it.
static bool HasGrownSinceSeason12(const AFortPoiVolume* Volume, const FSeason12Transform& Transform)
{
    return Transform.bLocation && Transform.SavedSize > 0.0f && Volume->CurrentFortPoiVolumeSize > Transform.SavedSize * 1.0001f && HasTagUnder(Volume, L"Athena.Quests.");
}

// The transform 12.61 has for a volume, if its brush is 12.61's. Not where the build has no quest indicator data (Season 11,
// 12.00), whose volumes were other ones.
// 16.00 keeps three character volumes as 15.50 has them (name, brush and saved size) though the characters and the map table's entries for
// two of them are gone: where 15.50 placed them, by those entries and Bandolier's patrol path.
static const FSeason12Transform Season16Transforms[] =
{
    { L"Athena.Location.UnNamedPOI.Tandem.PretzelRestaurant_P", FVector(512.0f, 512.0f, 512.0f), 3145728.0f, true, FVector(56852.0f, 68964.0f, 16.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_UnNamed_BushrangerB" },
    { L"Athena.Location.POI.Tandem.MountainMeadow", FVector(512.0f, 512.0f, 512.0f), 3145728.0f, true, FVector(-85760.0f, 42388.0f, 5936.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_UnNamed_Longshot" },
    { L"Athena.Location.UnNamedPOI.Tandem.FlushBuilding", FVector(1024.0f, 1024.0f, 1024.0f), 12582912.0f, true, FVector(-87579.0f, -30254.0f, -3484.0f), 0.0f, FVector(1.0f, 1.0f, 1.0f), L"FortPoiVolume_UnNamed_FlushFactory_Tandem" },
};

static const FSeason12Transform* FindSeason12Transform(const AFortPoiVolume* Volume, const FVector& BrushExtent)
{
    if (!UFortQuestIndicatorData::IsAvailable())
    {
        return nullptr;
    }
    const float Size = Volume->CurrentFortPoiVolumeSize;
    const auto IsItsOwn = [&](const FSeason12Transform& Transform)
    {
        const FVector Off = Transform.BrushExtent - BrushExtent;
        const bool bBrush = FMath::Abs(Off.X) < 1.0f && FMath::Abs(Off.Y) < 1.0f && FMath::Abs(Off.Z) < 1.0f
            && (Transform.SavedSize == 0.0f ? Size > 0.0f : FMath::Abs(Size - Transform.SavedSize) <= Transform.SavedSize * 0.0001f || HasGrownSinceSeason12(Volume, Transform));
        return bBrush && (!Transform.Name || Volume->GetName().Equals(Transform.Name)) && Volume->LocationTags.GameplayTags.Contains(FGameplayTag(FName(Transform.Tag)));
    };
    for (const FSeason12Transform& Transform : Winter2021Transforms)
    {
        if (IsItsOwn(Transform))
        {
            return &Transform;
        }
    }
    if (Packed::Changelist() >= Season16Changelist)
    {
        for (const FSeason12Transform& Transform : Season16Transforms)
        {
            if (IsItsOwn(Transform))
            {
                return &Transform;
            }
        }
    }
    if (Packed::Changelist() >= Snowdown2020Changelist)
    {
        for (const FSeason12Transform& Transform : Snowdown2020Transforms)
        {
            if (IsItsOwn(Transform))
            {
                return &Transform;
            }
        }
    }
    if (Packed::Changelist() >= Season15Changelist)
    {
        for (const FSeason12Transform& Transform : Season14Transforms)
        {
            if (IsItsOwn(Transform))
            {
                return &Transform;
            }
        }
    }
    for (const FSeason12Transform& Transform : Season12Transforms)
    {
        if (IsItsOwn(Transform))
        {
            return &Transform;
        }
    }
    return nullptr;
}

bool AFortPoiVolume::FindSeason12Location(const FGameplayTagContainer& Tags, const FVector& Marked, FVector& OutLocation)
{
    for (const FSeason12Transform& Transform : Season12Transforms)
    {
        const float WidestHalf = FMath::Max(Transform.BrushExtent.X * Transform.Scale.X, Transform.BrushExtent.Y * Transform.Scale.Y);
        if (Transform.bLocation && Tags.GameplayTags.Contains(FGameplayTag(FName(Transform.Tag))) && IsQuestLocationAstray(Marked, Transform.Location, WidestHalf))
        {
            OutLocation = Transform.Location;
            return true;
        }
    }
    return false;
}

// The scale of a brush whose axes were scaled each by its own number of quarters, up to four times, when only one such scale gives
// the saved size: 15.00's Hunter's Haven (3.25, 2.5, 1) and Butter Barn (0.75, 0.5, 1). 14.60's volumes have two with one answer, and
// it is Epic's for both; the cubes among them have several, as it can't be seen which axis is which.
static bool FindQuarterScale(double Size, const double (&Squares)[3], FVector& OutScale)
{
    constexpr int32_t Quarters = 16;
    int32_t Found = 0;
    for (int32_t X = 1; X <= Quarters; ++X)
    {
        for (int32_t Y = 1; Y <= Quarters && Squares[2] > 0.0; ++Y)
        {
            const double Rest = (Size * 4.0 - Squares[0] * X * X - Squares[1] * Y * Y) / Squares[2];
            const int32_t Z = Rest > 0.0 ? static_cast<int32_t>(std::lround(std::sqrt(Rest))) : 0;
            if (Z < 1 || Z > Quarters)
            {
                continue;
            }
            // Within the rounding of the saved float.
            const double Scaled = (Squares[0] * X * X + Squares[1] * Y * Y + Squares[2] * Z * Z) / 4.0;
            if (std::abs(Scaled - Size) <= Size * 0.00000015)
            {
                ++Found;
                OutScale = FVector(X * 0.25f, Y * 0.25f, Z * 0.25f);
            }
        }
    }
    return Found == 1;
}

// How much a volume's saved size (CurrentFortPoiVolumeSize) is larger than its brush: the brush component's scale, which
// the cook took with the component. 1 without a saved size (before 10.0) or a brush. The size is one number, so a scale
// that isn't the same on every axis comes out as their mean, unless
// - 12.61 has the volume's own (Season12Transforms); or
// - it was scaled on X and Y or on one axis only: then that scale comes out a round number (a multiple of 1/32 or 1/20, as
//   they are set in the editor) where the mean doesn't. 12.61's Scrap Yard (0.625 on X and Y), Sweaty Sands (1.1 on X), Box
//   Factory and teddy bears' base do, and none of its other volumes comes out wrong; 13.00's Catty Corner (1.125 on X and Y)
//   and flooded Weeping Woods (0.8) are the same.
static FVector BrushScaleOf(const AFortPoiVolume* Volume, const FVector& BrushExtent)
{
    const double Size = static_cast<float>(Volume->CurrentFortPoiVolumeSize);
    const double Squares[3] = { static_cast<double>(BrushExtent.X) * BrushExtent.X, static_cast<double>(BrushExtent.Y) * BrushExtent.Y, static_cast<double>(BrushExtent.Z) * BrushExtent.Z };
    const double BrushSize = 4.0 * (Squares[0] + Squares[1] + Squares[2]);
    if (Size <= 0.0 || BrushSize <= 0.0)
    {
        return FVector(1.0f, 1.0f, 1.0f);
    }
    if (const FSeason12Transform* Transform = FindSeason12Transform(Volume, BrushExtent))
    {
        const FVector Scaled(BrushExtent.X * Transform->Scale.X, BrushExtent.Y * Transform->Scale.Y, BrushExtent.Z * Transform->Scale.Z);
        return Transform->SavedSize > 0.0f && !HasGrownSinceSeason12(Volume, *Transform) ? Transform->Scale : Transform->Scale * FMath::Sqrt(static_cast<float>(Size) / (4.0f * Scaled.SizeSquared()));
    }
    const auto IsRound = [](double Scale)
    {
        const auto Off = [Scale](double Steps) { return std::abs(Scale * Steps - std::round(Scale * Steps)) / Steps; };
        return Scale > 0.25 && Scale < 4.0 && FMath::Min(Off(32.0), Off(20.0)) < 0.00002;
    };
    const double Mean = std::sqrt(Size / BrushSize);
    if (UFortQuestIndicatorData::IsAvailable() && std::abs(Mean - 1.0) > 0.00002 && !IsRound(Mean))
    {
        // The axes scaled: X and Y, X, Y, Z.
        for (const int32_t Axes : { 3, 1, 2, 4 })
        {
            double Kept = 0.0;
            double Changed = 0.0;
            for (int32_t Axis = 0; Axis < 3; ++Axis)
            {
                (Axes >> Axis & 1 ? Changed : Kept) += Squares[Axis];
            }
            const double Squared = Changed > 0.0 ? (Size / 4.0 - Kept) / Changed : 0.0;
            if (Squared > 0.0 && IsRound(std::sqrt(Squared)))
            {
                const float Scale = static_cast<float>(std::sqrt(Squared));
                return FVector(Axes & 1 ? Scale : 1.0f, Axes & 2 ? Scale : 1.0f, Axes & 4 ? Scale : 1.0f);
            }
        }
        FVector Quarters;
        if (Packed::Changelist() >= Season15Changelist && FindQuarterScale(Size, Squares, Quarters))
        {
            return Quarters;
        }
    }
    return FVector(1.0f, 1.0f, 1.0f) * static_cast<float>(Mean);
}

// A point or half size of the brush at a volume's scale.
static FVector ScaledBy(const FVector& Point, const FVector& Scale)
{
    return FVector(Point.X * Scale.X, Point.Y * Scale.Y, Point.Z * Scale.Z);
}

// The brush's bounds (its UModel's, in the volume's space at scale 1): the extent, and the origin in OutOrigin. Zero
// where the bounds can't be read.
static FVector BrushExtentOf(const AFortPoiVolume* Volume, ptrdiff_t BoundsOffset, FVector& OutOrigin)
{
    OutOrigin = FVector();
    const UObject* Model = reinterpret_cast<const UObject*>(static_cast<UModel*>(Volume->Brush));
    if (BoundsOffset < 0 || !Model)
    {
        return FVector();
    }
    const float* Bounds = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Model) + BoundsOffset);
    OutOrigin = FVector(Bounds[0], Bounds[1], Bounds[2]);
    return FVector(Bounds[3], Bounds[4], Bounds[5]);
}

// The volume's own half size: its brush at the scale its saved size gives back (BrushScaleOf).
static FVector OwnExtentOf(const AFortPoiVolume* Volume, ptrdiff_t BoundsOffset, FVector& OutOrigin)
{
    const FVector Extent = BrushExtentOf(Volume, BoundsOffset, OutOrigin);
    return ScaledBy(Extent, BrushScaleOf(Volume, Extent));
}

// The middle of a volume whose place the build's quest data or 12.61 gives (FFamily::Known).
static bool FindKnownMiddle(const AFortPoiVolume* Volume, const FWorldData& Data, ptrdiff_t BoundsOffset, FVector& OutMiddle)
{
    if (!Data.HasQuestLocations())
    {
        return false;
    }
    FVector Origin;
    const FVector Extent = BrushExtentOf(Volume, BoundsOffset, Origin);
    const FSeason12Transform* const Transform = FindSeason12Transform(Volume, Extent);
    FString Source;
    bool bPivot = false;
    const FVector Scale = BrushScaleOf(Volume, Extent);
    const FVector* const Season12Location = Transform && Transform->bLocation ? &Transform->Location : nullptr;
    if (!FindQuestIndicatorLocation(Volume, Data, OutMiddle, bPivot, Source)
        || IsOnlyMarked(bPivot, Season12Location, Transform && HasGrownSinceSeason12(Volume, *Transform))
        || (Season12Location && IsQuestLocationAstray(OutMiddle, *Season12Location, FMath::Max(Extent.X * Scale.X, Extent.Y * Scale.Y))))
    {
        if (!Season12Location)
        {
            return false;
        }
        OutMiddle = Transform->Location;
        bPivot = true;
    }
    OutMiddle = bPivot ? OutMiddle + TurnedBy(ScaledBy(Origin, Scale), Transform ? Transform->Yaw : 0.0f) : OutMiddle;
    return true;
}

// Where a volume of this half size stands so that it holds the plots the world settings tag with Tag and no other. The
// tags were baked from the volumes: a plot has a volume's tag when its foundation's location was inside it. 11.11's map
// proves it: each of its named places and landmarks with tagged plots has such a spot at its own size, some only a few
// metres wide. It is the one nearest InOutCentre, the middle of the plots (10.x's volumes, whose brushes the server assets
// have, are mostly within 20 m of it). False when there is none (the biomes, which aren't boxes).
static bool FitToPlots(const FWorldData& Data, const FName& Tag, const FVector& Extent, FVector& InOutCentre)
{
    FBox Holds;
    TArray<FVector> Others;
    for (const FMapPlot& Plot : Data.MapPlots)
    {
        if (Plot.Tags->GameplayTags.Contains(FGameplayTag(Tag)))
        {
            Holds += Plot.Location;
        }
        else
        {
            Others.Add(Plot.Location);
        }
    }
    // The centres from which the volume reaches every plot of its own.
    const FVector Low = Holds.Max - Extent;
    const FVector High = Holds.Min + Extent;
    if (!Holds.IsValid || Low.X > High.X || Low.Y > High.Y)
    {
        return false;
    }
    const FVector Middle(FMath::Clamp(InOutCentre.X, Low.X, High.X), FMath::Clamp(InOutCentre.Y, Low.Y, High.Y), 0.0f);
    const auto IsFree = [&Others, &Extent](float X, float Y)
    {
        return !Others.ContainsByPredicate([&](const FVector& Other) { return FMath::Abs(Other.X - X) < Extent.X && FMath::Abs(Other.Y - Y) < Extent.Y; });
    };
    // The nearest free centre has each coordinate at the middle's, at an end of the range, or where another plot just leaves
    // the volume.
    TArray<float> Xs;
    TArray<float> Ys;
    for (const FVector& End : { Middle, Low, High })
    {
        Xs.Add(End.X);
        Ys.Add(End.Y);
    }
    for (const FVector& Other : Others)
    {
        for (const float Side : { -1.0f, 1.0f })
        {
            const float X = Other.X + Side * (Extent.X + 1.0f);
            const float Y = Other.Y + Side * (Extent.Y + 1.0f);
            if (X >= Low.X && X <= High.X)
            {
                Xs.Add(X);
            }
            if (Y >= Low.Y && Y <= High.Y)
            {
                Ys.Add(Y);
            }
        }
    }
    bool bFound = false;
    float Nearest = 0.0f;
    for (const float X : Xs)
    {
        for (const float Y : Ys)
        {
            const float Distance = std::hypot(X - Middle.X, Y - Middle.Y);
            if ((!bFound || Distance < Nearest) && IsFree(X, Y))
            {
                bFound = true;
                Nearest = Distance;
                InOutCentre.X = X;
                InOutCentre.Y = Y;
            }
        }
    }
    return bFound;
}

// UModel::Bounds, the brush's bounds in the volume's space (an FBoxSphereBounds: Origin, BoxExtent, SphereRadius).
// UModel has no reflected members, so its offset is found once from the brushes themselves: the one offset where
// every brush holds a box with positive extents and a sphere radius between its largest extent and the box's
// diagonal, as the bounds built from the brush's points are.
static ptrdiff_t ModelBoundsOffset(const TArray<const UObject*>& Models)
{
    static ptrdiff_t Offset = -1;
    if (Offset >= 0 || Models.Num() == 0)
    {
        return Offset;
    }
    const auto Fits = [](const UObject* Model, ptrdiff_t At)
    {
        const float* Values = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Model) + At);
        if (!Finder::IsReadable(Values, sizeof(float) * 7))
        {
            return false;
        }
        for (int32_t Index = 0; Index < 7; ++Index)
        {
            if (!FMath::IsFinite(Values[Index]) || FMath::Abs(Values[Index]) > 1.0e7f)
            {
                return false;
            }
        }
        const float EX = Values[3];
        const float EY = Values[4];
        const float EZ = Values[5];
        const float Radius = Values[6];
        if (EX < 1.0f || EY < 1.0f || EZ < 1.0f)
        {
            return false;
        }
        return Radius >= FMath::Max3(EX, EY, EZ) - 1.0f && Radius <= FMath::Sqrt(EX * EX + EY * EY + EZ * EZ) + 1.0f;
    };
    for (ptrdiff_t At = sizeof(void*) * 5; At < 0x400; At += 4)
    {
        if (!Models.ContainsByPredicate([&](const UObject* Model) { return !Fits(Model, At); }))
        {
            Offset = At;
            UE_LOG(LogFort, Log, TEXT("POI: UModel::Bounds at +0x%llX (checked on %d brushes)"), At, Models.Num());
            break;
        }
    }
    return Offset;
}

namespace
{
    // Where a UModel has the arrays a brush's faces are in (4.24, 13.00: TTransArrays before Bounds; ModelGeometry).
    struct FModelGeometry
    {
        ptrdiff_t Nodes = -1;
        ptrdiff_t Verts = -1;
        ptrdiff_t Points = -1;
    };

    // An FBspNode (64 bytes): its plane, its first vertex in UModel::Verts and their number.
    struct FModelNode
    {
        FVector Normal;
        float W;
        int32_t iVertPool;
        uint8_t Unused[34];
        uint8_t NumVertices;
        uint8_t NodeFlags;
        int32_t iLeaf[2];
    };
    static_assert(sizeof(FModelNode) == 64 && offsetof(FModelNode, NumVertices) == 54);

    // An FVert (24 bytes): its point in UModel::Points.
    struct FModelVert
    {
        int32_t pVertex;
        int32_t Unused[5];
    };

    struct FModelArray
    {
        const void* Data;
        int32_t Num;
        int32_t Max;
    };
}

static const FModelArray* ModelArrayAt(const UObject* Model, ptrdiff_t At, size_t ElementSize)
{
    const FModelArray* Array = reinterpret_cast<const FModelArray*>(reinterpret_cast<const uint8_t*>(Model) + At);
    const bool bArray = Finder::IsReadable(Array, sizeof(FModelArray)) && Array->Data && Array->Num > 0 && Array->Num <= Array->Max && Array->Max < 0x100000
        && Finder::IsReadable(Array->Data, ElementSize * Array->Num);
    return bArray ? Array : nullptr;
}

// The brush seen from above: the polygons of its upward faces, in the volume's space at scale 1. The client cook keeps the
// brush's BSP though it strips the brush component. Empty unless their bounds are the model's own.
static TArray<TArray<FVector>> FootprintOf(const UObject* Model, const FModelGeometry& Geometry, ptrdiff_t BoundsOffset)
{
    TArray<TArray<FVector>> Faces;
    const FModelArray* Nodes = Model && Geometry.Nodes >= 0 ? ModelArrayAt(Model, Geometry.Nodes, sizeof(FModelNode)) : nullptr;
    const FModelArray* Verts = Nodes ? ModelArrayAt(Model, Geometry.Verts, sizeof(FModelVert)) : nullptr;
    const FModelArray* Points = Verts ? ModelArrayAt(Model, Geometry.Points, sizeof(FVector)) : nullptr;
    if (!Points)
    {
        return Faces;
    }
    FBox Outline;
    for (int32_t Index = 0; Index < Nodes->Num; ++Index)
    {
        const FModelNode& Node = static_cast<const FModelNode*>(Nodes->Data)[Index];
        const bool bNode = FMath::Abs(Node.Normal.SizeSquared() - 1.0f) < 0.01f && Node.iVertPool >= 0 && Node.iVertPool + Node.NumVertices <= Verts->Num;
        if (!bNode)
        {
            return {};
        }
        if (Node.Normal.Z <= 0.5f || Node.NumVertices < 3)
        {
            continue;
        }
        TArray<FVector> Face;
        for (int32_t Vertex = 0; Vertex < Node.NumVertices; ++Vertex)
        {
            const int32_t Point = static_cast<const FModelVert*>(Verts->Data)[Node.iVertPool + Vertex].pVertex;
            if (Point < 0 || Point >= Points->Num)
            {
                return {};
            }
            Face.Add(static_cast<const FVector*>(Points->Data)[Point]);
            Outline += Face[Vertex];
        }
        Faces.Add(MoveTemp(Face));
    }
    const float* Bounds = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Model) + BoundsOffset);
    const FVector Middle = Outline.GetCenter();
    const FVector Extent = Outline.GetExtent();
    const bool bBounds = Outline.IsValid && FMath::Abs(Middle.X - Bounds[0]) < 2.0f && FMath::Abs(Middle.Y - Bounds[1]) < 2.0f && FMath::Abs(Extent.X - Bounds[3]) < 2.0f
        && FMath::Abs(Extent.Y - Bounds[4]) < 2.0f;
    return bBounds ? Faces : TArray<TArray<FVector>>();
}

// UModel's Nodes, Verts and Points, found once from the brushes themselves as Bounds is: the three arrays from which nine in
// ten brushes' upward faces give back their own bounds. All -1 where there are none (the volumes keep plain boxes).
static const FModelGeometry& ModelGeometry(const TArray<const UObject*>& Models, ptrdiff_t BoundsOffset)
{
    static FModelGeometry Found;
    static bool bLooked = false;
    if (bLooked || BoundsOffset < 0 || Models.Num() == 0)
    {
        return Found;
    }
    bLooked = true;
    TArray<ptrdiff_t> Arrays;
    for (ptrdiff_t At = sizeof(void*) * 5; At < BoundsOffset + 0x100; At += sizeof(void*))
    {
        if (ModelArrayAt(Models[0], At, sizeof(FVector)))
        {
            Arrays.Add(At);
        }
    }
    for (const ptrdiff_t Nodes : Arrays)
    {
        for (const ptrdiff_t Verts : Arrays)
        {
            for (const ptrdiff_t Points : Arrays)
            {
                const FModelGeometry Geometry{ Nodes, Verts, Points };
                if (Nodes == Verts || Verts == Points || Nodes == Points || FootprintOf(Models[0], Geometry, BoundsOffset).Num() == 0)
                {
                    continue;
                }
                int32_t Fitting = 0;
                for (const UObject* Model : Models)
                {
                    Fitting += FootprintOf(Model, Geometry, BoundsOffset).Num() > 0 ? 1 : 0;
                }
                if (Fitting * 10 >= Models.Num() * 9)
                {
                    Found = Geometry;
                    UE_LOG(LogFort, Log, TEXT("POI: UModel's Nodes at +0x%llX, Verts at +0x%llX, Points at +0x%llX (they give %d of %d brushes' bounds)"), Nodes, Verts, Points, Fitting, Models.Num());
                    return Found;
                }
            }
        }
    }
    UE_LOG(LogFort, Log, TEXT("POI: UModel's faces weren't found (%d arrays); the volumes are plain boxes"), Arrays.Num());
    return Found;
}

// A brush's outline standing on the map (its actor at Pivot, at Scale, turned by Yaw) as boxes side by side, between Low and
// High: strips along X, each as wide in Y as the outline is at its middle. Epic's shapes are eight-sided for the most part
// (a box round one is a fifth too large) and the biomes hollow ones; the strips give them to about one part in 24.
static TArray<FBox> FootprintBoxes(const TArray<TArray<FVector>>& Faces, const FVector& Pivot, const FVector& Scale, float Yaw, float Low, float High)
{
    TArray<TArray<FVector>> Placed;
    TArray<float> Cuts;
    FBox Outline;
    for (const TArray<FVector>& Face : Faces)
    {
        TArray<FVector> Corners;
        for (const FVector& Point : Face)
        {
            const FVector Corner = Pivot + TurnedBy(ScaledBy(Point, Scale), Yaw);
            Corners.Add(Corner);
            Cuts.Add(Corner.X);
            Outline += Corner;
        }
        Placed.Add(MoveTemp(Corners));
    }
    TArray<FBox> Boxes;
    if (!Outline.IsValid)
    {
        return Boxes;
    }
    const float Step = (Outline.Max.X - Outline.Min.X) / 24.0f;
    Sort(Cuts.GetData(), Cuts.Num(), [](float A, float B) { return A < B; });
    // The strips of the last X still open to being continued, as indices into Boxes.
    TArray<int32_t> Open;
    for (int32_t Cut = 0; Cut + 1 < Cuts.Num(); ++Cut)
    {
        const float Width = Cuts[Cut + 1] - Cuts[Cut];
        const int32_t Parts = FMath::Max(1, FMath::FloorToInt(Width / FMath::Max(Step, 1.0f) + 0.5f));
        for (int32_t Part = 0; Width > 1.0f && Part < Parts; ++Part)
        {
            const float From = Cuts[Cut] + Width * Part / Parts;
            const float To = Cuts[Cut] + Width * (Part + 1) / Parts;
            const float Middle = (From + To) * 0.5f;
            TArray<FVector> Spans;
            for (const TArray<FVector>& Corners : Placed)
            {
                FBox Span;
                for (int32_t Index = 0; Index < Corners.Num(); ++Index)
                {
                    const FVector& A = Corners[Index];
                    const FVector& B = Corners[(Index + 1) % Corners.Num()];
                    if ((A.X > Middle) != (B.X > Middle))
                    {
                        Span += FVector(0.0f, A.Y + (B.Y - A.Y) * (Middle - A.X) / (B.X - A.X), 0.0f);
                    }
                }
                if (Span.IsValid && Span.Max.Y - Span.Min.Y > 1.0f)
                {
                    Spans.Add(FVector(Span.Min.Y, Span.Max.Y, 0.0f));
                }
            }
            Sort(Spans.GetData(), Spans.Num(), [](const FVector& A, const FVector& B) { return A.X < B.X; });
            TArray<FVector> Joined;
            for (const FVector& Span : Spans)
            {
                if (Joined.Num() > 0 && Span.X <= Joined[Joined.Num() - 1].Y + 1.0f)
                {
                    Joined[Joined.Num() - 1].Y = FMath::Max(Joined[Joined.Num() - 1].Y, Span.Y);
                }
                else
                {
                    Joined.Add(Span);
                }
            }
            TArray<int32_t> Next;
            for (const FVector& Span : Joined)
            {
                const int32_t* Same = Open.FindByPredicate([&](int32_t Index) { return FMath::Abs(Boxes[Index].Min.Y - Span.X) < 1.0f && FMath::Abs(Boxes[Index].Max.Y - Span.Y) < 1.0f; });
                if (Same)
                {
                    Boxes[*Same].Max.X = To;
                    Next.Add(*Same);
                }
                else
                {
                    Next.Add(Boxes.Num());
                    Boxes.Add(FBox(FVector(From, Span.X, Low), FVector(To, Span.Y, High)));
                }
            }
            Open = MoveTemp(Next);
        }
    }
    return Boxes;
}

// How a volume's brush is turned where its actor stands. The rotation is cooked out with the component, and nearly all of
// Epic's stand unturned (12.61). Two signs of one that doesn't:
// - a long brush across the long plot it stands on lies along it, a quarter turned: 12.61's Purple and Yellow bridges and
//   the volume under Purple, and none of the long volumes that stand unturned;
// - a volume with a region of the discovery mask that would lie off it and, turned, lies on it: 13.00's Rickety Rig for WL4
//   to WL2, which is 28,000 from the rig unless it is turned half round (13.20 saved that volume again, unturned, there).
static float TurnOf(const AFortPoiVolume* Volume, const FWorldData& Data, const FVector& Pivot, const FVector& Extent, const FVector& Origin)
{
    constexpr float Long = 1.5f;
    const auto IsLong = [](float A, float B) { return FMath::Max(A, B) >= FMath::Min(A, B) * Long; };
    if (IsLong(Extent.X, Extent.Y))
    {
        const FPlot* Nearest = nullptr;
        float NearestDistance = 4000.0f;
        for (const FPlot& Plot : Data.Plots)
        {
            const float Distance = std::hypot(Plot.Place.Origin.X - Pivot.X, Plot.Place.Origin.Y - Pivot.Y);
            if (Distance < NearestDistance && Plot.Words.Contains(FString(L"poi")) && !IsTerrainTile(Data, Plot.Place))
            {
                Nearest = &Plot;
                NearestDistance = Distance;
            }
        }
        const FVector PlotExtent = Nearest ? Nearest->Place.Box.GetExtent() : FVector();
        if (Nearest && IsLong(PlotExtent.X, PlotExtent.Y) && (PlotExtent.X > PlotExtent.Y) != (Extent.X > Extent.Y))
        {
            return 90.0f;
        }
    }
    const int32_t BitId = DiscoverMinimapBitIdOf(Volume);
    if (BitId <= 0 || !Data.Mask.Pixels)
    {
        return 0.0f;
    }
    const auto Share = [&](float Yaw)
    {
        constexpr int32_t Samples = 24;
        int32_t Inside = 0;
        for (int32_t X = 0; X < Samples; ++X)
        {
            for (int32_t Y = 0; Y < Samples; ++Y)
            {
                const FVector Point = Origin + FVector(Extent.X * ((X + 0.5f) * 2.0f / Samples - 1.0f), Extent.Y * ((Y + 0.5f) * 2.0f / Samples - 1.0f), 0.0f);
                Inside += Data.Mask.IsInRegion(Pivot + TurnedBy(Point, Yaw), BitId) ? 1 : 0;
            }
        }
        return static_cast<float>(Inside) / (Samples * Samples);
    };
    float Best = 0.0f;
    if (Share(0.0f) < 0.2f)
    {
        float BestShare = 0.5f;
        for (const float Yaw : { 180.0f, 90.0f, 270.0f })
        {
            const float Turned = Share(Yaw);
            if (Turned > BestShare)
            {
                BestShare = Turned;
                Best = Yaw;
            }
        }
    }
    return Best;
}

// How far a volume goes along one axis to hold a thing: not at all where it does already, else to the thing's middle.
static float MoveOver(float Min, float Max, float ThingMin, float ThingMax)
{
    return ThingMin >= Min && ThingMax <= Max ? 0.0f : (ThingMin + ThingMax - Min - Max) * 0.5f;
}

// The boxes Core gave its volumes, for the manager's tick list and the log. Weak: a plot the calendar turns off in the match
// takes its level's volumes along, and another one can get a freed one's address.
static TMap<TWeakObjectPtr<AFortPoiVolume>, FBox>& FallbackBoxes()
{
    static TMap<TWeakObjectPtr<AFortPoiVolume>, FBox> Boxes;
    return Boxes;
}

// What gave each of those volumes its place, for the summary line.
namespace
{
    struct FPlacedBy
    {
        FString Kind;
        EPlaceTrust Trust = EPlaceTrust::WorkedOut;
    };
}

static TMap<TWeakObjectPtr<AFortPoiVolume>, FPlacedBy>& PlacedBy()
{
    static TMap<TWeakObjectPtr<AFortPoiVolume>, FPlacedBy> Sources;
    return Sources;
}

// The volumes RestorePoiVolumes couldn't place (they have GiveUnplacedBrushComponent's empty component), for its next run.
static TSet<TWeakObjectPtr<AFortPoiVolume>>& UnplacedVolumes()
{
    static TSet<TWeakObjectPtr<AFortPoiVolume>> Volumes;
    return Volumes;
}

// Takes out the volumes that are gone.
static void ForgetGoneVolumes()
{
    TArray<TWeakObjectPtr<AFortPoiVolume>> Gone;
    for (const TPair<TWeakObjectPtr<AFortPoiVolume>, FBox>& Entry : FallbackBoxes())
    {
        if (!Entry.Key.IsValid())
        {
            Gone.Add(Entry.Key);
        }
    }
    for (const TWeakObjectPtr<AFortPoiVolume>& Volume : UnplacedVolumes())
    {
        if (!Volume.IsValid())
        {
            Gone.Add(Volume);
        }
    }
    for (const TWeakObjectPtr<AFortPoiVolume>& Volume : Gone)
    {
        FallbackBoxes().Remove(Volume);
        PlacedBy().Remove(Volume);
        UnplacedVolumes().Remove(Volume);
    }
}

static void LogUnplaced(const AFortPoiVolume* Volume, const FString& Reason, bool bRetryLater)
{
    if (bRetryLater)
    {
        UE_LOG(LogFort, Log, TEXT("POI: %s (%s) not placed yet (tried again when the match starts): %s"), *Volume->GetName(), *Volume->DescribeLocationTags(), *Reason);
        return;
    }
    UE_LOG(LogFort, Warning, TEXT("POI: %s (%s) not placed: %s"), *Volume->GetName(), *Volume->DescribeLocationTags(), *Reason);
}

// One line for all the volumes so far, whichever run placed them: what a new build's first boot is read for.
static void LogLocations(int32_t Epics, bool bRetryLater)
{
    TMap<FString, int32_t> Kinds;
    int32_t OwnCount = 0;
    int32_t Season12Count = 0;
    int32_t WorkedOutCount = 0;
    FString WorkedOut;
    for (const TPair<TWeakObjectPtr<AFortPoiVolume>, FPlacedBy>& Placed : PlacedBy())
    {
        const AFortPoiVolume* const Volume = Placed.Key.Get();
        if (!Volume)
        {
            continue;
        }
        const FPlacedBy& By = Placed.Value;
        if (By.Trust == EPlaceTrust::BuildsOwn)
        {
            ++OwnCount;
            ++Kinds.FindOrAdd(By.Kind);
        }
        else if (By.Trust == EPlaceTrust::Season12)
        {
            ++Season12Count;
        }
        else
        {
            ++WorkedOutCount;
            WorkedOut += FString::Printf(L"%s%s by %s", WorkedOut.IsEmpty() ? L"" : L"; ", *Volume->DescribeLocationTags(), *By.Kind);
        }
    }
    FString Own;
    for (const TPair<FString, int32_t>& Kind : Kinds)
    {
        Own += FString::Printf(L"%s%d %s", Own.IsEmpty() ? L"" : L", ", Kind.Value, *Kind.Key);
    }
    FString None;
    for (const TWeakObjectPtr<AFortPoiVolume>& Weak : UnplacedVolumes())
    {
        const AFortPoiVolume* const Volume = Weak.Get();
        None += Volume ? FString::Printf(L"%s%s", None.IsEmpty() ? L"" : L"; ", *Volume->DescribeLocationTags()) : FString();
    }
    UE_LOG(LogFort, Log, TEXT("POI: this build's locations%s: %d stand, %d don't. %d by the build's own data (%s), %d with Epic's brush, %d where 12.61 had them, %d worked out (%s). Without a place: %s"),
        bRetryLater ? L" before the match starts" : L"", PlacedBy().Num() + Epics, UnplacedVolumes().Num(), OwnCount, Own.IsEmpty() ? L"none" : *Own, Epics, Season12Count, WorkedOutCount,
        WorkedOut.IsEmpty() ? L"none" : *WorkedOut, None.IsEmpty() ? L"none" : *None);
}

// A placed volume's box under each place its Athena.Location tags name (FindKindInPlace).
static void AddPlacedPlace(const AFortPoiVolume* Volume, const FBox& Box, FWorldData& Data)
{
    if (!Box.IsValid)
    {
        return;
    }
    for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
    {
        if (const FString Key = PlaceKeyOf(Tag.TagName.ToString()); !Key.IsEmpty())
        {
            Data.PlacedPlaces.FindOrAdd(Key).Add(Box);
        }
    }
}

// The body setups Core gave the volumes, and the world they were made for.
static TArray<UBodySetup*>& PoiBodySetups()
{
    static TArray<UBodySetup*> BodySetups;
    return BodySetups;
}

static FWeakObjectPtr& PoiWorld()
{
    static FWeakObjectPtr World;
    return World;
}

// A new world (the server's map reload after a match): the last world's volumes are gone, so are their boxes (a
// new volume can take a freed one's address), and their body setups are let go.
static void ForgetPoiVolumesOf(UWorld* World)
{
    if (PoiWorld().Get() == reinterpret_cast<UObject*>(World))
    {
        ForgetGoneVolumes();
        return;
    }
    if (PoiBodySetups().Num() > 0)
    {
        UE_LOG(LogFort, Log, TEXT("POI: a new world; the last one's %d volume shapes are let go"), PoiBodySetups().Num());
    }
    for (UBodySetup* BodySetup : PoiBodySetups())
    {
        BodySetup->RemoveFromRoot();
    }
    PoiBodySetups().Empty();
    FallbackBoxes().Empty();
    PlacedBy().Empty();
    UnplacedVolumes().Empty();
    PoiWorld() = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
}

// 3.5's AFortPoiVolume::CheckPawnOverlap (3.5.1 0xA44FA0, from AFortPoiManager's tick, 0xA74120) tests the pawn's
// bounds against the volume's BrushComponent's Bounds (0xA687C0) before PoiCollisionComp's overlap test, without
// checking the component: with the brush component cooked out, the server crashed reading null's Bounds as soon as a
// player's pawn was on the map (#262). The volume gets the component it was saved with, unregistered (no physics or
// render state, as the shape is PoiCollisionComp's), with BodySetup and Bounds for its shape. 3.0 to 3.3 never read it.
static void GiveBrushComponent(AFortPoiVolume* Volume, UBodySetup* BodySetup, const FBoxSphereBounds& Bounds)
{
    // A volume placed on a later run (UnplacedVolumes) keeps the component its first run gave it: a second object of the
    // same name and outer would replace the first in place.
    UBrushComponent* BrushComponent = UnplacedVolumes().Contains(Volume) ? static_cast<UBrushComponent*>(Volume->GetBrushComponent()) : nullptr;
    BrushComponent = BrushComponent ? BrushComponent
                                    : NewObject<UBrushComponent>(reinterpret_cast<UObject*>(Volume), UBrushComponent::StaticClass(), FName(L"BrushComponent0"));
    if (BrushComponent)
    {
        BrushComponent->BrushBodySetup = BodySetup;
        BrushComponent->GetBounds() = Bounds;
        Volume->BrushComponent = BrushComponent;
    }
}

// A volume Core couldn't place covers nothing, but the manager still ticks it, so it needs a component too: bounds of no
// size far below the map, which no pawn's bounds reach, so the test ends there (3.5.1 crashed on 50v50 v2's join with
// the quest volumes the world's data names no place for). No body setup: nothing past the bounds test runs.
static FBoxSphereBounds NowhereBounds()
{
    FBoxSphereBounds Nowhere;
    Nowhere.Origin = FVector(0.0f, 0.0f, -1000000.0f);
    return Nowhere;
}

static void GiveUnplacedBrushComponent(AFortPoiVolume* Volume)
{
    GiveBrushComponent(Volume, nullptr, NowhereBounds());
    UnplacedVolumes().Add(Volume);
}

// The shape's boxes, round Origin.
static void AddBoxElems(UBodySetup* BodySetup, const TArray<FBox>& Boxes, const FVector& Origin)
{
    for (const FBox& Box : Boxes)
    {
        FKBoxElem& Elem = BodySetup->AggGeom.BoxElems.AddDefaulted();
        const FVector Size = Box.Max - Box.Min;
        Elem.Center = Box.GetCenter() - Origin;
        Elem.X = Size.X;
        Elem.Y = Size.Y;
        Elem.Z = Size.Z;
    }
}

// Does what AFortPoiVolume::PostInitializeComponents does with a brush component, with Boxes, whose bounds are Box, for its
// shape.
static bool InitPoiBody(AFortPoiVolume* Volume, const FBox& Box, const TArray<FBox>& Boxes)
{
    UFortPoiCollisionComponent* PoiCollisionComp = Volume->PoiCollisionComp;
    // The body keeps only a weak pointer to its setup, as it does to the brush component's, so Core keeps the setup
    // (rooted). It lives in the transient package, not in the component: the garbage collector keeps a live
    // object's outers, so a rooted setup inside the volume kept the whole world from being collected. The map
    // reload after a match then found the old world, its actors gone, and the next game mode's GetWorldSettings
    // read null (3.0 and 3.1 crashed there).
    static UObject* TransientPackage = StaticFindObject(nullptr, nullptr, L"/Engine/Transient");
    UBodySetup* BodySetup = PoiCollisionComp && TransientPackage ? NewObject<UBodySetup>(TransientPackage, UBodySetup::StaticClass()) : nullptr;
    if (!BodySetup)
    {
        return false;
    }
    BodySetup->AddToRoot();
    PoiBodySetups().Add(BodySetup);
    AddBoxElems(BodySetup, Boxes, Box.GetCenter());

    FTransform Transform;
    Transform.Translation = Box.GetCenter();
    PoiCollisionComp->PoiBodyInstance.InitBody(BodySetup, Transform, PoiCollisionComp, nullptr);

    // AVolume::GetBounds (11.00 CL-9562734 0x36E4520) asks the brush component's CalcBounds, which (0x3148EC0) takes
    // the brush body setup's shapes where they lie and ignores the component's transform. With the body's own setup
    // (box at the origin) every volume's bounds sat at the world origin, so the Phoebe bus drop's volume lookup by a
    // squad leader's marker (UFortServerBotManagerAthena, 0x13BEE80) never found the volume. The brush component gets
    // its own setup with the shape where the volume is. Only on builds running Epic's bots, the ones that read it.
    UBodySetup* BrushBodySetup = BodySetup;
    if (FCoreAthenaBotManager::HasNativePlayerBots())
    {
        if (UBodySetup* Placed = NewObject<UBodySetup>(TransientPackage, UBodySetup::StaticClass()))
        {
            Placed->AddToRoot();
            PoiBodySetups().Add(Placed);
            AddBoxElems(Placed, Boxes, FVector());
            BrushBodySetup = Placed;
        }
    }
    GiveBrushComponent(Volume, BrushBodySetup, FBoxSphereBounds(Box));
    return true;
}
namespace
{

    // ECollisionShape::Sphere's FCollisionShape (4.20: the shape type, then the box's three floats or the radius).
    struct FCollisionShapeSphere
    {
        int32_t ShapeType = 2;
        float Radius = 0.0f;
        float Unused[2] = {};
    };
}

// UFortPoiCollisionComponent's OverlapComponent override (3.0 0x9FA6C0, slot 0xFC): sub rsp; add rcx,
// PoiBodyInstance; ...; call FBodyInstance::OverlapTest. The slot CheckPawnOverlap and GetTagsForPawnLocation call.
// 16.00 (CL-15685441 0x4349518, slot 0x10C) clears the call's last argument first: sub rsp; and qword [rsp+20h], 0; add rcx.
static int32_t OverlapComponentIndex(UFortPoiCollisionComponent* Component)
{
    static int32_t Index = -2;
    if (Index != -2)
    {
        return Index;
    }
    Index = -1;
    UObject* Default = UFortPoiCollisionComponent::StaticClass()->GetDefaultObject(false);
    void** VTable = Default ? *reinterpret_cast<void***>(Default) : nullptr;
    const int32_t BodyOffset = static_cast<int32_t>(reinterpret_cast<uintptr_t>(&Component->PoiBodyInstance) - reinterpret_cast<uintptr_t>(Component));
    for (int32_t Slot = 0; VTable && Slot < 0x200 && Index < 0; ++Slot)
    {
        const uint8_t* Code = static_cast<const uint8_t*>(VTable[Slot]);
        if (!Finder::IsReadable(Code, 24) || Code[0] != 0x48 || Code[1] != 0x83 || Code[2] != 0xEC)
        {
            continue;
        }
        const uint8_t* const Add = Code[4] == 0x48 && Code[5] == 0x83 && Code[6] == 0x64 && Code[7] == 0x24 && Code[9] == 0x00 ? Code + 10 : Code + 4;
        if (Add[0] == 0x48 && Add[1] == 0x81 && Add[2] == 0xC1 && *reinterpret_cast<const int32_t*>(Add + 3) == BodyOffset)
        {
            Index = Slot;
        }
    }
    return Index;
}

// Asks the volume's PoiCollisionComp, as CheckPawnOverlap does, whether a 50 cm sphere at Location overlaps it.
static bool OverlapsPoint(AFortPoiVolume* Volume, const FVector& Location)
{
    UFortPoiCollisionComponent* Component = Volume->PoiCollisionComp;
    const int32_t Index = Component ? OverlapComponentIndex(Component) : -1;
    if (Index < 0)
    {
        return false;
    }
    using FOverlapComponent = bool (*)(UFortPoiCollisionComponent* This, const FVector& Pos, const FQuat& Rot, const FCollisionShapeSphere& Shape);
    const FOverlapComponent OverlapComponent = reinterpret_cast<FOverlapComponent>((*reinterpret_cast<void***>(Component))[Index]);
    FCollisionShapeSphere Sphere;
    Sphere.Radius = 50.0f;
    return OverlapComponent(Component, Location, FQuat(), Sphere);
}

FString AFortPoiVolume::DescribeLocationTags() const
{
    FString Tags;
    for (const FGameplayTag& Tag : LocationTags.GameplayTags)
    {
        Tags += Tags.IsEmpty() ? L"" : L", ";
        Tags += Tag.TagName.ToString();
    }
    return Tags.IsEmpty() ? FString(L"no tags") : Tags;
}

FBox AFortPoiVolume::GetFallbackBox() const
{
    const FBox* Found = FallbackBoxes().Find(this);
    return Found ? *Found : FBox();
}

FBox AFortPoiVolume::GetShapeBox() const
{
    const FBox Fallback = GetFallbackBox();
    if (Fallback.IsValid)
    {
        return Fallback;
    }
    // Epic's own brush. A volume Core couldn't place has a stand-in of no size (GiveUnplacedBrushComponent).
    UPrimitiveComponent* const Brush = GetBrushComponent();
    if (!Brush || Brush->GetBounds().BoxExtent.X < 1.0f)
    {
        return FBox();
    }
    return FBox(Brush->GetBounds().Origin - Brush->GetBounds().BoxExtent, Brush->GetBounds().Origin + Brush->GetBounds().BoxExtent);
}

bool AFortPoiVolume::RestoreActorBounds()
{
    // Epic's own brush (server assets) counts too: it is registered, so the volume's actor bounds hold it as they are.
    const FBox Box = GetShapeBox();
    UFortPoiCollisionComponent* const Collision = PoiCollisionComp;
    if (!Box.IsValid || !Collision)
    {
        return false;
    }
    FVector Origin;
    FVector Extent;
    GetActorBounds(false, Origin, Extent);
    if (Box.IsInside(Origin) && Extent.SizeSquared() > 1.0f)
    {
        return true;
    }
    Collision->GetBounds() = FBoxSphereBounds(Box);
    GetActorBounds(false, Origin, Extent);
    static int32_t Logged = 0;
    if (Logged < 2)
    {
        ++Logged;
        UE_LOG(LogFort, Log, TEXT("POI: %s (%s) takes its box as its actor bounds: centre %s, extent %s"), *GetName(), *DescribeLocationTags(), *Describe(Origin), *Describe(Extent));
    }
    return Box.IsInside(Origin);
}

static AFortPoiManager* GetMatchPoiManager(UWorld* World);

bool AFortPoiVolume::FindTaggedLocation(UWorld* World, const FGameplayTag& Tag, FVector& OutLocation)
{
#if WITH_SERVER_CODE
    if (!World || !StaticClass() || Tag.TagName.IsNone())
    {
        return false;
    }
    // The match's manager lists only the volumes whose calendar events hold (InitializePoiManager), so 13.00's Fortilla is
    // the one of its four for the water level now. Before it is filled, and where it has none for the tag, any volume.
    const AFortPoiManager* const Manager = Member_EventsEnabledDuring.IsAvailable() ? GetMatchPoiManager(World) : nullptr;
    const TArray<AFortPoiVolume*> Active = Manager ? static_cast<const TArray<AFortPoiVolume*>&>(Manager->AllPoiVolumes) : TArray<AFortPoiVolume*>();
    const bool bActiveOnly = Active.ContainsByPredicate([&Tag](const AFortPoiVolume* Volume) { return Volume && Volume->LocationTags.GameplayTags.Contains(Tag) && Volume->GetShapeBox().IsValid; });
    float LargestArea = -1.0f;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, StaticClass()))
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        if (!Volume || !Volume->LocationTags.GameplayTags.Contains(Tag) || (bActiveOnly && !Active.Contains(Volume)))
        {
            continue;
        }
        const FBox Box = Volume->GetShapeBox();
        if (!Box.IsValid)
        {
            continue;
        }
        const float Area = Box.GetExtent().X * Box.GetExtent().Y;
        if (Area > LargestArea)
        {
            LargestArea = Area;
            OutLocation = Box.GetCenter();
        }
    }
    if (LargestArea >= 0.0f)
    {
        return true;
    }
    AFortWorldSettings* const Settings = AFortWorldSettings::HasBuildingFoundationTags() ? Cast<AFortWorldSettings>(reinterpret_cast<UObject*>(World->GetWorldSettings(false, false))) : nullptr;
    if (!Settings)
    {
        return false;
    }
    FBox Plots;
    TStructArray<FBuildingFoundationStreamingData>& StreamingData = Settings->BuildingFoundationStreamingData;
    for (int32_t Index = 0; Index < StreamingData.Num(); ++Index)
    {
        FGameplayTagContainer& Tags = StreamingData[Index].GameplayTags;
        if (Tags.GameplayTags.Contains(Tag))
        {
            Plots += static_cast<FVector>(StreamingData[Index].FoundationLocation);
        }
    }
    if (Plots.IsValid)
    {
        OutLocation = Plots.GetCenter();
    }
    return Plots.IsValid != 0;
#else
    return false;
#endif
}

// Epic's data fault, fixed on the owner's word of 2026-12-25: 14.30's (and 14.40's, 14.50's and 14.60's) Apollo_LocationVolumes has Doctor Doom's statue as
// FortPoiVolume_Quest_Statue, Athena.Location.Quest.Awake.Statue, without a discovery. In 14.10 and 14.20 it was
// FortPoiVolume_Unnamed_Statue, Athena.Location.UnNamedPOI.Awake.Statue, and that is the place quest_awakenings_hightowerdate_q02
// (Doom's awakening, whose steps 3 and 4 it opens) and Quest_S11_Discover_Landmarks' visit_landmark_awakestatue still ask for.
// So a place the discovery quests ask for that no volume has goes to the volume with the same place's Quest tag.
// The volume needs the UFortPoi_DiscoverableComponent as well: without a discovery entry for a landmark's tag the build's
// AFortPoiManager::ProcessTagDeltaForController (14.30 0x2149C20) takes every visit for the first one (Gameplay.Action.Player.Discover),
// and AthenaObjectiveStatXPTable's Popup_LandmarkDiscovered gives its XP each time. The client has neither the tag nor the
// component; its map draws nothing for an entry it knows no place of (0x1FC6560).
void AFortPoiVolume::RestoreLandmarkTags(UWorld* World)
{
#if WITH_SERVER_CODE
    if ((Packed::Changelist() != 14456520 && Packed::Changelist() != 14550713 && Packed::Changelist() != 14643651 && Packed::Changelist() != 14786821) || !World || !StaticClass() || !UFortPoi_DiscoverableComponent::StaticClass() || !UFortPoi_DiscoverableComponent::HasQuestObjective()
        || !HasInstanceComponents())
    {
        return;
    }
    const TArray<AActor*> Volumes = UGameplayStatics::GetAllActorsOfClass(World, StaticClass());
    const auto FindVolume = [&Volumes](const FGameplayTag& Tag) -> AFortPoiVolume*
    {
        AActor* const* const Found = Volumes.FindByPredicate([&Tag](AActor* Actor) { return Actor && static_cast<AFortPoiVolume*>(Actor)->LocationTags.GameplayTags.Contains(Tag); });
        return Found ? static_cast<AFortPoiVolume*>(*Found) : nullptr;
    };
    // The quests that keep the discoveries, as the other volumes' components name them.
    TMap<FString, UObject*> DiscoveryQuests;
    for (AActor* Actor : Volumes)
    {
        for (UActorComponent* Component : Actor ? Actor->GetComponentsByClass(UFortPoi_DiscoverableComponent::StaticClass()) : TArray<UActorComponent*>())
        {
            const TAssetPtr<UObject>& Quest = static_cast<UFortPoi_DiscoverableComponent*>(Component)->QuestPartOf;
            const FString Path = Quest.ToStringReference().ToString();
            if (!Path.IsEmpty() && !DiscoveryQuests.Contains(Path))
            {
                DiscoveryQuests.Add(Path, Quest.LoadSynchronous());
            }
        }
    }
    for (const TPair<FString, UObject*>& Quest : DiscoveryQuests)
    {
        for (const TPair<FName, FGameplayTag>& Place : UFortQuestManager::GetObjectivePlaces(Quest.Value))
        {
            const TArray<FString> Segments = TagSegments(Place.Value.TagName.ToString());
            if (Segments.Num() != 5 || !Segments[2].Equals(L"UnNamedPOI", ESearchCase::IgnoreCase) || FindVolume(Place.Value))
            {
                continue;
            }
            const FGameplayTag QuestTag{ FName(*FString::Printf(L"Athena.Location.Quest.%s.%s", *Segments[3], *Segments[4])) };
            AFortPoiVolume* const Volume = FindVolume(QuestTag);
            if (!Volume || Volume->GetComponentsByClass(UFortPoi_DiscoverableComponent::StaticClass()).Num() > 0)
            {
                continue;
            }
            // Not registered: the map discovery looks its components up by class and owner (0x1FBFCE0).
            UFortPoi_DiscoverableComponent* const Discoverable = NewObject<UFortPoi_DiscoverableComponent>(reinterpret_cast<UObject*>(Volume), UFortPoi_DiscoverableComponent::StaticClass(),
                FName(L"FortPoi_Discoverable"));
            if (!Discoverable)
            {
                continue;
            }
            Discoverable->QuestPartOf.SetPath(Quest.Key);
            Discoverable->QuestObjectiveBackendName = Place.Key;
            TArray<UActorComponent*> InstanceComponents = Volume->InstanceComponents;
            InstanceComponents.Add(Discoverable);
            Volume->InstanceComponents = InstanceComponents;
            Volume->LocationTags.AddTag(Place.Value);
            UE_LOG(LogFort, Log, TEXT("POI: %s has its landmark's tag again: %s (%s)"), *Volume->GetName(), *Volume->DescribeLocationTags(), *Place.Key.ToString());
        }
    }
#endif
}

int32_t AFortPoiVolume::RestorePoiVolumes(UWorld* World, const ULevel* OnlyLevel)
{
#if WITH_SERVER_CODE
    UClass* VolumeClass = World ? StaticClass() : nullptr;
    if (!VolumeClass || !Finder::ResolvePoiVolumeLive())
    {
        return 0;
    }
    ForgetPoiVolumesOf(World);

    // Dev only, -PoiFallbackCheck: a dry run of Core's own placement for the volumes that have Epic's brush, to see what a
    // build whose server assets lack the location volumes level would get. Nothing of theirs is changed: each one's box is
    // worked out as a brushless volume's is and logged against Epic's bounds ("POI check: ..."). The volumes that really
    // lack a brush are then placed as if every volume lacked one (the numbered sets count them all).
    static const bool bFallbackCheck = FParse::Param(FCommandLine::Get(), L"PoiFallbackCheck");
    const bool bRetry = UnplacedVolumes().Num() > 0 || FallbackBoxes().Num() > 0;
    int32_t Epics = 0;
    TArray<AFortPoiVolume*> Shapeless;
    TArray<AFortPoiVolume*> Compared;
    // The volumes placed already: Core's from an earlier run (the sets count them), and every placed one's box by its
    // place (FindKindInPlace).
    TArray<AFortPoiVolume*> PlacedBefore;
    TArray<AFortPoiVolume*> WithShape;
    for (AActor* Actor : GetActorsOf<AFortPoiVolume>(World, OnlyLevel))
    {
        AFortPoiVolume* Volume = static_cast<AFortPoiVolume*>(Actor);
        if (!Volume)
        {
            continue;
        }
        if (FallbackBoxes().Contains(Volume))
        {
            PlacedBefore.Add(Volume);
            WithShape.Add(Volume);
            continue;
        }
        // One an earlier run couldn't place has the empty brush component GiveUnplacedBrushComponent gave it.
        if (Volume->GetBrushComponent() && !UnplacedVolumes().Contains(Volume))
        {
            WithShape.Add(Volume);
            if (bRetry)
            {
                continue;
            }
            ++Epics;
            UE_LOG(LogFort, Log, TEXT("POI: %s (%s) has its brush (server assets): Epic's own shape, no fallback"), *Volume->GetName(), *Volume->DescribeLocationTags());
            if (bFallbackCheck)
            {
                Compared.Add(Volume);
            }
            continue;
        }
        Shapeless.Add(Volume);
    }
    if (Shapeless.Num() == 0 && Compared.Num() == 0)
    {
        UE_LOG(LogFort, Log, TEXT("POI: no volume lacks its brush (%d with Epic's)"), Epics);
        return 0;
    }

    const bool bMapPoiData = UsesMapPoiData();
    TArray<const UObject*> Models;
    // Lower case, so FString's case-insensitive set holds what a case-sensitive one would.
    TSet<FString> Subjects;
    TArray<AFortPoiVolume*> Resolving = Shapeless;
    Resolving.Append(Compared);
    // The quest volumes last: one may be a thing in a place the others give (FindKindInPlace). The biomes before them, after
    // the places (Farmland is round Frenzy Farm), as are 15.00's characters outside them (FindCharacterPlace).
    const auto Turn = [](const AFortPoiVolume& Volume)
    {
        const bool bAfterPlaces = HasTagUnder(&Volume, L"Athena.Location.Biome.") || HasTagUnder(&Volume, L"Athena.Location.POI.Tandem.") || HasTagUnder(&Volume, L"Athena.Location.UnNamedPOI.Tandem.");
        return HasTagUnder(&Volume, L"Athena.Quests.") ? 2 : bAfterPlaces ? 1 : 0;
    };
    StableSort(Resolving.GetData(), Resolving.Num(), [&Turn](const AFortPoiVolume& A, const AFortPoiVolume& B) { return Turn(A) < Turn(B); });
    TArray<AFortPoiVolume*> SetMembers = Resolving;
    SetMembers.Append(PlacedBefore);
    for (AFortPoiVolume* Volume : SetMembers)
    {
        if (const UObject* Model = reinterpret_cast<const UObject*>(static_cast<UModel*>(Volume->Brush)))
        {
            Models.Add(Model);
        }
        if (const FSubject Subject = SubjectOf(Volume, bMapPoiData); !Subject.Name.IsEmpty())
        {
            Subjects.Add(Subject.Name.ToLower());
        }
    }
    const ptrdiff_t BoundsOffset = ModelBoundsOffset(Models);
    // Without the quest indicator data no volume's own location is known, so none is given its brush's outline.
    const FModelGeometry Geometry = bMapPoiData && UFortQuestIndicatorData::IsAvailable() ? ModelGeometry(Models, BoundsOffset) : FModelGeometry();

    FWorldData Data;
    Data.World = World;
    Data.bMapPoiData = bMapPoiData;
    // Season 11 on, the ones this run can't place are tried again when the match starts (AFortPoiManager::
    // HandleMatchHasStarted): the levels the calendar picks (13.00's water levels: Apollo_POI_SlurpySwamp_002b with a bus
    // stop and three No Fishing signs) stream in after the world is initialized, when this first run is.
    const bool bRetryLater = bMapPoiData && !bRetry && !bFallbackCheck;
    Data.bRetryLater = bRetryLater;
    Data.ModelBounds = BoundsOffset;
    Data.Geometry = &Geometry;
    Data.OnlyLevel = OnlyLevel;
    GatherPlots(World, Data);
    // A level shown in the match: its own plot places its volumes, and the rest of the world's data costs a second and a half.
    if (!OnlyLevel)
    {
        GatherCameras(World, Data);
        GatherTaggedActors(World, Subjects, Data);
    }
    if (bMapPoiData)
    {
        if (!OnlyLevel)
        {
            GatherTerrain(World, Data);
            GatherDiscoveryMask(World, Data);
            GatherActorClasses(World, Data);
        }
        GatherQuestIndicatorData(Data);
        for (AFortPoiVolume* Volume : WithShape)
        {
            AddPlacedPlace(Volume, Volume->GetShapeBox(), Data);
        }
        UE_LOG(LogFort, Log, TEXT("POI: %d actors on the terrain tiles, %d actor classes in the world; discovery mask %s; quest indicator data: %s"), Data.Terrain.Num(), Data.ActorClasses.Num(),
            *(Data.Mask.Pixels ? FString(L"read") : L"missing: " + Data.Mask.Missing), *Data.QuestSource);

        // The numbered sets, and the plots a subject of several words names in full (ResolveByName).
        Data.PlotNamedBy.AddDefaulted(Data.Plots.Num());
        for (AFortPoiVolume* Volume : SetMembers)
        {
            const FSubject Subject = SubjectOf(Volume, bMapPoiData);
            if (Volume->LocationTags.Num() > 0)
            {
                Data.SameTag.FindOrAdd(Volume->LocationTags.GameplayTags[0].TagName).Add(Volume);
            }
            if (!Subject.Family.IsEmpty())
            {
                FFamily& Family = Data.Families.FindOrAdd(Subject.Family);
                bool bTop = false;
                FVector Origin;
                const FVector OwnExtent = OwnExtentOf(Volume, BoundsOffset, Origin);
                FVector Known;
                if (const FString EndPlace = EndPlaceOf(Volume, bTop); !EndPlace.IsEmpty())
                {
                    Family.EndPlaces.AddUnique(EndPlace);
                }
                else if (FindKnownMiddle(Volume, Data, BoundsOffset, Known))
                {
                    Family.Known.Add(Known);
                }
                else
                {
                    Family.Numbers.Add(Subject.Number);
                }
                Family.Margin = FMath::Max(Family.Margin, FMath::Max(OwnExtent.X, OwnExtent.Y));
            }
            TArray<FString> SubjectWords = NameWords(Subject.Name);
            for (int32_t Index = 0; SubjectWords.Num() > 1 && Index < Data.Plots.Num(); ++Index)
            {
                if (NamesSubject(Data.Plots[Index].Words, SubjectWords))
                {
                    Data.PlotNamedBy[Index].AddUnique(Subject.Name.ToLower());
                }
            }
        }
        for (TPair<FString, FFamily>& Family : Data.Families)
        {
            Sort(Family.Value.Numbers.GetData(), Family.Value.Numbers.Num(), [](int32_t A, int32_t B) { return A < B; });
        }
        for (TPair<FName, TArray<const AFortPoiVolume*>>& Same : Data.SameTag)
        {
            Sort(Same.Value.GetData(), Same.Value.Num(), [](const AFortPoiVolume& A, const AFortPoiVolume& B) { return FCString::Strcmp(*A.GetName(), *B.GetName()) < 0; });
        }
    }
    UE_LOG(LogFort, Log, TEXT("POI: %d volumes without a brush; the world has %d streamed plots (%d location tags on them from the world settings), %d arena cameras (%s), and %d actors tagged with a volume's subject"),
        Shapeless.Num(), Data.Plots.Num(), Data.TaggedPlots.Num(), Data.Cameras.Num(), Data.CameraSource.IsEmpty() ? L"none found" : *Data.CameraSource,
        [&Data]() { int32_t Count = 0; for (const auto& [Leaf, Places] : Data.TaggedActors) Count += Places.Num(); return Count; }());

    TArray<FVector> Containers;
    for (AActor* Container : GetActorsOf<ABuildingContainer>(World, OnlyLevel))
    {
        Containers.Add(Container->GetTransform().Translation);
    }

    int32_t Shaped = 0;
    int32_t Unplaced = 0;
    int32_t Overlapping = 0;
    TMap<FString, int32_t> ShapedByKind;
    int32_t ComparedPlaced = 0;
    int32_t ComparedAtEpics = 0;
    float ComparedShare = 0.0f;
    TMap<FString, int32_t> ComparedByKind;
    for (AFortPoiVolume* Volume : Resolving)
    {
        const bool bCompare = Compared.Contains(Volume);
        const FString Name = Volume->GetName();
        const FSubject Subject = SubjectOf(Volume, bMapPoiData);
        FString Reason = L"its location tags name nothing";
        FVector UnusedOrigin;
        const FVector ResolveExtent = OwnExtentOf(Volume, BoundsOffset, UnusedOrigin);
        const FVector UnscaledExtent = BrushExtentOf(Volume, BoundsOffset, UnusedOrigin);
        const FSeason12Transform* const Transform = FindSeason12Transform(Volume, UnscaledExtent);
        const FResolved Resolved = Subject.Name.IsEmpty() ? FResolved()
            : Resolve(Volume, Subject, Data, Transform && Transform->bLocation ? &Transform->Location : nullptr, Transform && HasGrownSinceSeason12(Volume, *Transform), FMath::Max(UnscaledExtent.X, UnscaledExtent.Y), FMath::Max(ResolveExtent.X, ResolveExtent.Y), Reason);
        if (Resolved.Places.Num() == 0 && bCompare)
        {
            UE_LOG(LogFort, Log, TEXT("POI check: %s (%s) would not be placed: %s"), *Name, *Volume->DescribeLocationTags(), *Reason);
            continue;
        }
        if (Resolved.Places.Num() == 0)
        {
            ++Unplaced;
            GiveUnplacedBrushComponent(Volume);
            LogUnplaced(Volume, Reason, bRetryLater);
            continue;
        }

        // The brush's size (UModel bounds, at scale 1), or what the volume covers where that is larger.
        FVector BrushOrigin;
        const FVector BrushExtent = BrushExtentOf(Volume, BoundsOffset, BrushOrigin);
        // The world settings also tag the terrain tile (32768 x 32768) a place's ground is on: 11.00's BeachsideMansion (A4)
        // and HollyHedges (B5), from 11.10 SaltySprings (D4) and MountainMeadow (E7) too; 9.00's pirate camps. Beside its own
        // plots the tile only says where the place is, unless the volume is larger than two of them (Season 11's biomes). A
        // volume with nothing but tiles has their foundations' locations inside it (9.00's snow face), not all of them.
        const bool bTilesArePoints = Resolved.bFromMapData && Resolved.Places.ContainsByPredicate([&Data, &BrushExtent](const FPlace& Place)
        {
            const FVector Tile = Place.Box.GetExtent();
            return IsTerrainTile(Data, Place) && BrushExtent.X > 0.0f && BrushExtent.X * BrushExtent.Y < Tile.X * Tile.Y * 2.0f;
        });
        const bool bOnlyTiles = !Resolved.Places.ContainsByPredicate([&Data](const FPlace& Place) { return !IsTerrainTile(Data, Place); });
        FBox Covered;
        FString PlaceNames;
        for (const FPlace& Place : Resolved.Places)
        {
            const bool bPoint = bTilesArePoints && IsTerrainTile(Data, Place);
            if (bPoint && !bOnlyTiles)
            {
                continue;
            }
            Covered += bPoint ? FBox(Place.Origin, Place.Origin) : Place.Box;
            PlaceNames += PlaceNames.IsEmpty() ? L"" : L" + ";
            PlaceNames += Place.Name;
        }
        const FVector Reach = Covered.GetExtent();

        // Places in separate groups, together more than twice the volume's own size, aren't one place: the data matched
        // the subject's word in unrelated places (11.00's PowerDam and BoatLaunch over every *power* and *boat* plot,
        // Chair over every fast-food chair). One box over them all covered most of the map, so landing anywhere visited
        // those locations, completed their Quest_S11_W01a discovery objectives and revealed them on the map.
        const bool bBrushKnown = BrushExtent.X > 0.0f && BrushExtent.Y > 0.0f;
        const bool bBeyondBrush = !bBrushKnown || Reach.X > BrushExtent.X * 2.0f || Reach.Y > BrushExtent.Y * 2.0f;
        const int32_t Groups = Resolved.Places.Num() > 1 && bBeyondBrush && !Resolved.bFromMapData && !Resolved.bInPlace ? CountPlaceGroups(Resolved.Places, bBrushKnown ? FMath::Max(BrushExtent.X, BrushExtent.Y) : 0.0f) : 1;
        if (Groups > 1 && bCompare)
        {
            UE_LOG(LogFort, Log, TEXT("POI check: %s (%s) would not be placed: the %s give %d places in %d groups over %.0f x %.0f, beyond its brush %s"), *Name, *Volume->DescribeLocationTags(),
                *Resolved.Source, Resolved.Places.Num(), Groups, Reach.X * 2.0f, Reach.Y * 2.0f, *(bBrushKnown ? Describe(BrushExtent) : FString(L"(unknown)")));
            continue;
        }
        if (Groups > 1)
        {
            ++Unplaced;
            GiveUnplacedBrushComponent(Volume);
            LogUnplaced(Volume, FString::Printf(L"the %s give %d places in %d groups over %.0f x %.0f, beyond its brush %s", *Resolved.Source, Resolved.Places.Num(), Groups, Reach.X * 2.0f,
                Reach.Y * 2.0f, *(bBrushKnown ? Describe(BrushExtent) : FString(L"(unknown)"))), bRetryLater);
            continue;
        }
        FVector Extent(FMath::Max(BrushExtent.X, Reach.X), FMath::Max(BrushExtent.Y, Reach.Y), BrushExtent.Z > 0.0f ? BrushExtent.Z : FMath::Max(Reach.Z, 1000.0f));
        FVector Centre = Covered.GetCenter();
        const FVector BrushScale = Resolved.bUnscaled ? FVector(1.0f, 1.0f, 1.0f) : BrushScaleOf(Volume, BrushExtent);
        const FVector OwnExtent = ScaledBy(BrushExtent, BrushScale);
        const FVector OwnOrigin = ScaledBy(BrushOrigin, BrushScale);
        const bool bSizeKnown = bBrushKnown && Volume->CurrentFortPoiVolumeSize > 0.0f;
        const bool bFitted = Resolved.bFromMapData && bSizeKnown && !Resolved.PlotTag.IsNone() && FitToPlots(Data, Resolved.PlotTag, OwnExtent, Centre);
        if (bFitted)
        {
            Extent = OwnExtent;
        }
        // It stands on what it covers: from half its height below the base to one and a half above. Arena cameras stand
        // above the ground, so a box from cameras reaches a full height below the lowest.
        const float Base = Covered.Min.Z;
        const float Below = Resolved.bFromCameras ? Extent.Z : Extent.Z * 0.5f;
        FBox Box(FVector(Centre.X - Extent.X, Centre.Y - Extent.Y, Base - Below), FVector(Centre.X + Extent.X, Centre.Y + Extent.Y, Base + Extent.Z * 1.5f));
        // Before 10.0 the size isn't known, and a place can be wider than its plots (Snobby Shores' mansions), so it also has
        // the cameras' own box, a full height below the lowest.
        if (Resolved.Cameras.IsValid && !bFitted)
        {
            const FVector Middle = Resolved.Cameras.GetCenter();
            const FVector Spread = Resolved.Cameras.GetExtent();
            const FVector Half(FMath::Max(BrushExtent.X, Spread.X), FMath::Max(BrushExtent.Y, Spread.Y), Extent.Z);
            const float Lowest = Resolved.Cameras.Min.Z;
            Box += FBox(FVector(Middle.X - Half.X, Middle.Y - Half.Y, Lowest - Half.Z), FVector(Middle.X + Half.X, Middle.Y + Half.Y, Lowest + Half.Z * 1.5f));
        }
        float Yaw = 0.0f;
        FVector Moved(0.0f, 0.0f, 0.0f);
        if (Resolved.bFromLandmark)
        {
            // At its own size, standing over the landmark as the brush stands over the volume's origin (the mountains' brushes
            // reach 20,376 below and 4,940 above it). Without the brush's bounds: the cube of that size.
            const float CubeHalf = FMath::Sqrt(FMath::Max(static_cast<float>(Volume->CurrentFortPoiVolumeSize), 0.0f) / 12.0f);
            const FVector Own = bBrushKnown ? OwnExtent : FVector(CubeHalf, CubeHalf, CubeHalf);
            const FVector Landmark = Resolved.Places[0].Box.Min;
            const float MidZ = Landmark.Z + OwnOrigin.Z;
            // Where the actor's own location is known, round it as the brush was drawn; otherwise centred on the landmark.
            const FVector Offset = Resolved.bPivot && bBrushKnown ? FVector(OwnOrigin.X, OwnOrigin.Y, 0.0f) : FVector();
            Yaw = !bBrushKnown ? 0.0f : Transform ? Transform->Yaw : Resolved.Yaw != 0.0f ? Resolved.Yaw : !Resolved.bPivot ? 0.0f : TurnOf(Volume, Data, Landmark, Own, Offset);
            const FVector AlongX = TurnedBy(FVector(Own.X, 0.0f, 0.0f), Yaw);
            const FVector AlongY = TurnedBy(FVector(0.0f, Own.Y, 0.0f), Yaw);
            const FVector Half(FMath::Abs(AlongX.X) + FMath::Abs(AlongY.X), FMath::Abs(AlongX.Y) + FMath::Abs(AlongY.Y), Own.Z);
            const FVector Middle = Landmark + TurnedBy(Offset, Yaw);
            Box = FBox(FVector(Middle.X - Half.X, Middle.Y - Half.Y, MidZ - Half.Z), FVector(Middle.X + Half.X, Middle.Y + Half.Y, MidZ + Half.Z));
            if (Resolved.Thing.IsValid)
            {
                Moved = FVector(MoveOver(Box.Min.X, Box.Max.X, Resolved.Thing.Min.X, Resolved.Thing.Max.X), MoveOver(Box.Min.Y, Box.Max.Y, Resolved.Thing.Min.Y, Resolved.Thing.Max.Y),
                    MoveOver(Box.Min.Z, Box.Max.Z, Resolved.Thing.Min.Z, Resolved.Thing.Max.Z));
                Box = FBox(Box.Min + Moved, Box.Max + Moved);
            }
        }
        if (Resolved.bExact)
        {
            Box = Resolved.Places[0].Box;
        }
        if (Resolved.bInPlace)
        {
            // Over the thing's actors and plots, with its own size around them. Without the brush's bounds: the cube of that size.
            const float CubeHalf = FMath::Sqrt(FMath::Max(static_cast<float>(Volume->CurrentFortPoiVolumeSize), 0.0f) / 12.0f);
            const FVector Half = bBrushKnown ? OwnExtent : FVector(CubeHalf, CubeHalf, CubeHalf);
            Box = FBox(Covered.Min - Half, Covered.Max + Half);
        }
        const float LargeGameVolume = Volume->LargeGameVolume;
        const bool bShouldTickUpdate = LargeGameVolume * LargeGameVolume > (Box.Max - Box.Min).SizeSquared();
        const bool bMapPoi = bMapPoiData && IsMapPoi(Volume);
        if (bMapPoi && bShouldTickUpdate && bBrushKnown && Resolved.Places.Num() == 1 && Resolved.Places[0].bFoundation)
        {
            // A small one (the hatches) is tested in 3D by the manager's tick: it stands over its plot's foundation, where
            // the plot's level has its ground (the hatch doors at the level's Z 0), as its brush stands over the volume's
            // origin. The plot's box reaches far below the ground, so standing on its bottom put it under the hatch.
            const float MidZ = Resolved.Places[0].Origin.Z + BrushOrigin.Z;
            Box.Min.Z = MidZ - BrushExtent.Z;
            Box.Max.Z = MidZ + BrushExtent.Z;
        }
        // 11.00's AFortPoiManager (BuildPOIGrid, 0x...97F9C80 in IDA 13337's IDB) puts the volumes ShouldTickUpdate
        // calls large on a 2D grid: each cell asks the volume's PoiCollisionComp whether a box at the cell's middle at
        // Z 0 overlaps it, and a player's Visit comes from the cell under them at any height. Epic's map POI volumes
        // reach through Z 0 everywhere on the island; Core's boxes stand on what they cover, so a place above Z 0
        // (Retail Row, the E.G.O. camps on the hills, FN Radio) never got a cell, nor a Visit from the tick's 3D test
        // when the player stood below the box. A large map POI's shape is the column over its box, the grid's view of
        // it, whichever test the manager gives it.
        FBox Shape = Box;
        const bool bColumn = bMapPoi && !bShouldTickUpdate;
        if (bColumn)
        {
            Shape.Min.Z = -HALF_WORLD_MAX;
            Shape.Max.Z = HALF_WORLD_MAX;
        }
        if (bCompare)
        {
            // Against Epic's bounds, seen from above: "at Epic's place" when the middle of Core's box is inside Epic's; the
            // share is the boxes' common area over the area either covers.
            const FBoxSphereBounds& Bounds = Volume->GetBrushComponent()->GetBounds();
            const FBox Epic(Bounds.Origin - Bounds.BoxExtent, Bounds.Origin + Bounds.BoxExtent);
            const FVector Middle = Box.GetCenter();
            const bool bAtEpics = Middle.X >= Epic.Min.X && Middle.X <= Epic.Max.X && Middle.Y >= Epic.Min.Y && Middle.Y <= Epic.Max.Y;
            const float CommonX = FMath::Max(0.0f, FMath::Min(Box.Max.X, Epic.Max.X) - FMath::Max(Box.Min.X, Epic.Min.X));
            const float CommonY = FMath::Max(0.0f, FMath::Min(Box.Max.Y, Epic.Max.Y) - FMath::Max(Box.Min.Y, Epic.Min.Y));
            const float Common = CommonX * CommonY;
            const float Either = (Box.Max.X - Box.Min.X) * (Box.Max.Y - Box.Min.Y) + (Epic.Max.X - Epic.Min.X) * (Epic.Max.Y - Epic.Min.Y) - Common;
            const float Share = Either > 0.0f ? Common / Either : 0.0f;
            ++ComparedPlaced;
            ComparedAtEpics += bAtEpics ? 1 : 0;
            ComparedShare += Share;
            ++ComparedByKind.FindOrAdd(*Resolved.Kind ? FString(Resolved.Kind) : FString(L"other"));
            UE_LOG(LogFort, Log, TEXT("POI check: %s (%s) would be at %s - %s from %s: %s; Epic's is %s - %s: %s, %.0f from its middle, %.0f%% shared"), *Name, *Volume->DescribeLocationTags(),
                *Describe(Box.Min), *Describe(Box.Max), *Resolved.Source, *PlaceNames, *Describe(Epic.Min), *Describe(Epic.Max), bAtEpics ? L"at Epic's place" : L"NOT at Epic's place",
                FMath::Sqrt((Middle.X - Bounds.Origin.X) * (Middle.X - Bounds.Origin.X) + (Middle.Y - Bounds.Origin.Y) * (Middle.Y - Bounds.Origin.Y)), Share * 100.0f);
            continue;
        }
        // Its brush's own outline where its actor's location is known. Elsewhere the box, which forgives a place that is a little
        // off.
        TArray<FBox> Boxes = Resolved.bPivot && bBrushKnown
            ? FootprintBoxes(FootprintOf(reinterpret_cast<const UObject*>(static_cast<UModel*>(Volume->Brush)), Geometry, BoundsOffset), Resolved.Places[0].Box.Min + Moved, BrushScale, Yaw, Shape.Min.Z, Shape.Max.Z)
            : TArray<FBox>();
        if (Boxes.Num() == 0)
        {
            Boxes.Add(Shape);
        }
        if (!InitPoiBody(Volume, Shape, Boxes))
        {
            ++Unplaced;
            GiveUnplacedBrushComponent(Volume);
            UE_LOG(LogFort, Warning, TEXT("POI: %s (%s) couldn't be given a body"), *Name, *Volume->DescribeLocationTags());
            continue;
        }
        FallbackBoxes().FindOrAdd(Volume) = Box;
        PlacedBy().FindOrAdd(Volume) = { *Resolved.Kind ? FString(Resolved.Kind) : FString(L"other"), Resolved.Trust };
        UnplacedVolumes().Remove(Volume);
        if (UsesMapPoiData() && AFortPoiManager::HasPoiGrid())
        {
            // InitializePoiManager (13.00 0x1E42830) sorts by the actor bounds (ShouldTickUpdate, 0x1E55360), which reach
            // from the volume to PoiCollisionComp's point at the world origin until they are put right. So every small
            // volume (Catty Corner's vault, 2136 wide) went on the grid, whose cells test at Z 0: nothing visited it.
            Volume->RestoreActorBounds();
        }
        AddPlacedPlace(Volume, Box, Data);
        for (int32_t Index = 0; Resolved.bPivot && Index < Volume->LocationTags.Num(); ++Index)
        {
            if (const FString Key = PlaceKeyOf(Volume->LocationTags.GameplayTags[Index].TagName.ToString()); !Key.IsEmpty())
            {
                Data.PlacedPivots.FindOrAdd(Key) = Resolved.Places[0].Box.Min;
            }
        }
        ++Shaped;
        ++ShapedByKind.FindOrAdd(*Resolved.Kind ? FString(Resolved.Kind) : FString(L"other"));

        // What the manager's overlap test now says: inside at the middle of its largest box, outside well above it (beside a
        // column).
        const FBox* Largest = &Boxes[0];
        for (const FBox& Part : Boxes)
        {
            const FVector PartSize = Part.GetExtent();
            Largest = PartSize.X * PartSize.Y > Largest->GetExtent().X * Largest->GetExtent().Y ? &Part : Largest;
        }
        const bool bInside = OverlapsPoint(Volume, FVector(Largest->GetCenter().X, Largest->GetCenter().Y, Box.GetCenter().Z));
        const FVector Outside = bColumn ? FVector(Shape.Max.X + 10000.0f, Box.GetCenter().Y, Box.GetCenter().Z)
                                        : Box.GetCenter() + FVector(0, 0, (Box.Max.Z - Box.Min.Z) + 10000.0f);
        const bool bAbove = OverlapsPoint(Volume, Outside);
        Overlapping += bInside && !bAbove ? 1 : 0;

        int32_t ContainersInside = 0;
        for (const FVector& Location : Containers)
        {
            ContainersInside += Box.IsInside(Location) ? 1 : 0;
        }
        UE_LOG(LogFort, Log, TEXT("POI: %s at %s - %s from %s: %s (brush %s%s%s; %d containers inside%s%s%s)"), *Volume->DescribeLocationTags(), *Describe(Box.Min), *Describe(Box.Max), *Resolved.Source,
            *PlaceNames, *(BoundsOffset >= 0 ? Describe(BrushExtent) : FString(L"unknown")), Yaw != 0.0f ? *FString::Printf(L", turned %.0f", Yaw) : L"",
            Boxes.Num() > 1 ? *FString::Printf(L", its outline in %d strips", Boxes.Num()) : L"", ContainersInside, bShouldTickUpdate ? L", Visit" : L"",
            bColumn ? L", any height" : L"", bInside && !bAbove ? L"" : L", OVERLAP TEST FAILED");
    }
    FString ByKind;
    for (const TPair<FString, int32_t>& Kind : ShapedByKind)
    {
        ByKind += FString::Printf(L"%s%d by %s", ByKind.IsEmpty() ? L"" : L", ", Kind.Value, *Kind.Key);
    }
    UE_LOG(LogFort, Log, TEXT("POI: %d volumes placed from the world's data (%s; %d of %d pass the overlap test), %d with Epic's brush, %d not placed%s"), Shaped,
        ByKind.IsEmpty() ? L"none" : *ByKind, Overlapping, Shaped, Epics, Unplaced, bRetry ? L" (tried again when the match started)" : bRetryLater && Unplaced > 0 ? L" yet (tried again when the match starts)" : L"");
    if (!OnlyLevel)
    {
        // Not Epics: it leaves out the ones an earlier run counted.
        LogLocations(WithShape.Num() - PlacedBefore.Num(), bRetryLater);
    }
    if (bFallbackCheck)
    {
        FString ComparedKinds;
        for (const TPair<FString, int32_t>& Kind : ComparedByKind)
        {
            ComparedKinds += FString::Printf(L"%s%d by %s", ComparedKinds.IsEmpty() ? L"" : L", ", Kind.Value, *Kind.Key);
        }
        UE_LOG(LogFort, Log, TEXT("POI check (-PoiFallbackCheck): of %d volumes with Epic's brush, Core's own placement would place %d (%s): %d at Epic's place, %d not; %d not placed; %.0f%% shared on average"),
            Compared.Num(), ComparedPlaced, ComparedKinds.IsEmpty() ? L"none" : *ComparedKinds, ComparedAtEpics, ComparedPlaced - ComparedAtEpics, Compared.Num() - ComparedPlaced,
            ComparedPlaced > 0 ? ComparedShare * 100.0f / ComparedPlaced : 0.0f);
    }
    return Shaped;
#else
    return 0;
#endif
}

// The match's manager: the game state's PoiManager, which AFortGameModeAthena::InitGameState spawned (21.40 0x148FC94D0)
// and OnPlaylistDataLoaded's InitializePoiManager filled (0x148FD22D3). Chapter 2's Battle Royale map also has a manager
// placed in it (FortPoiManager_0 in 12.00 to 12.60 logs) that nothing initializes, so the first actor of the class is
// only the fallback for builds without the property (3.0's game mode keeps its manager unreflected at +0xBE8).
static AFortPoiManager* GetMatchPoiManager(UWorld* World)
{
    if (AFortGameState::HasPoiManager())
    {
        AFortGameState* GameState = World ? Cast<AFortGameState>(reinterpret_cast<UObject*>(World->GetGameState())) : nullptr;
        if (AFortPoiManager* PoiManager = GameState ? static_cast<AFortPoiManager*>(GameState->PoiManager) : nullptr)
        {
            return PoiManager;
        }
    }
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, AFortPoiManager::StaticClass()))
    {
        return static_cast<AFortPoiManager*>(Actor);
    }
    return nullptr;
}

// The fallback where the game mode's OnHandleMatchHasStarted can't call Core's native: the manager's list is looked
// for on a timer, InitializationCheckInterval seconds apart, until InitalizePoiManger has filled it.
static constexpr float InitializationCheckInterval = 0.25f;

static void CheckPoiManagerInitialization(FWeakObjectPtr Manager)
{
    AFortPoiManager* PoiManager = static_cast<AFortPoiManager*>(Manager.Get());
    UWorld* World = PoiManager ? PoiManager->GetWorld() : nullptr;
    if (!World)
    {
        return;
    }
    TArray<AFortPoiVolume*>& AllPoiVolumes = PoiManager->AllPoiVolumes;
    if (AllPoiVolumes.Num() == 0)
    {
        FTimerHandle CheckTimerHandle;
        World->GetTimerManager().SetTimer(CheckTimerHandle, FTimerDelegate::CreateLambda([Manager]() { CheckPoiManagerInitialization(Manager); }), InitializationCheckInterval, false);
        return;
    }
    PoiManager->HandleMatchHasStarted();
}

static AFortGameModeZone* GameModeOf(UWorld* World)
{
    return World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
}

// The manager whose match has started. Its volumes are listed, so one that comes later has to list itself.
static FWeakObjectPtr& StartedPoiManager()
{
    static FWeakObjectPtr Manager;
    return Manager;
}

static AFortPoiManager* GetStartedPoiManager(UWorld* World)
{
    AFortPoiManager* const Manager = World && FallbackBoxes().Num() > 0 && UsesMapPoiData() ? GetMatchPoiManager(World) : nullptr;
    return Manager && StartedPoiManager().Get() == reinterpret_cast<UObject*>(Manager) ? Manager : nullptr;
}

void AFortPoiVolume::HandleLevelShown(ULevel* Level)
{
#if WITH_SERVER_CODE
    UWorld* const World = GWorld;
    AFortPoiManager* const Manager = Level ? GetStartedPoiManager(World) : nullptr;
    if (!Manager)
    {
        return;
    }
    const TArray<AActor*> Volumes = GetActorsOf<AFortPoiVolume>(World, Level);
    if (Volumes.Num() == 0)
    {
        return;
    }
    const double Started = FPlatformTime::Seconds();
    if (Volumes.ContainsByPredicate([](AActor* Actor)
        {
            AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
            return !Volume->GetBrushComponent() || UnplacedVolumes().Contains(Volume);
        }))
    {
        RestorePoiVolumes(World, Level);
    }
    for (AActor* Actor : Volumes)
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        if (Volume->GetBrushComponent() && Volume->GetFallbackBox().IsValid)
        {
            Volume->GetBrushComponent()->GetBounds() = FBoxSphereBounds(Volume->GetFallbackBox());
        }
        Volume->PossiblyLateRegisterWithPoiManager(Manager);
    }
    UE_LOG(LogFort, Log, TEXT("POI: %d volumes of a level shown during the match took %.2f ms"), Volumes.Num(), (FPlatformTime::Seconds() - Started) * 1000.0);
#endif
}

void AFortPoiVolume::HandleLevelHidden(ULevel* Level)
{
#if WITH_SERVER_CODE
    if (!Level || !GetStartedPoiManager(GWorld))
    {
        return;
    }
    for (AActor* Actor : GetActorsOf<AFortPoiVolume>(GWorld, Level))
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        if (Volume->GetBrushComponent() && Volume->GetFallbackBox().IsValid)
        {
            Volume->GetBrushComponent()->GetBounds() = NowhereBounds();
            UE_LOG(LogFort, Log, TEXT("POI: %s (%s) covers nothing while its plot is off"), *Volume->GetName(), *Volume->DescribeLocationTags());
        }
    }
#endif
}

void AFortPoiVolume::PossiblyLateRegisterWithPoiManager(AFortPoiManager* PoiManager)
{
    // One for calendar events is the build's own to list: it did so as it was initialized, if they are on.
    if (!GetFallbackBox().IsValid || (HasEventsEnabledDuring() && EventsEnabledDuring.Num() > 0) || PoiManager->AllPoiVolumes.Contains(this))
    {
        return;
    }
    TArray<AFortPoiVolume*>& AllPoiVolumes = PoiManager->AllPoiVolumes;
    TArray<AFortPoiVolume*>& SmallTickUpdatedPoi = PoiManager->SmallTickUpdatedPoi;
    AllPoiVolumes.Add(this);
    // Whatever its size: the grid's cells are made.
    SmallTickUpdatedPoi.AddUnique(this);
    UE_LOG(LogFort, Log, TEXT("POI: %s (%s), whose level came in during the match, is on the manager's list"), *GetName(), *DescribeLocationTags());
}

void AFortPoiManager::HandleMatchHasStarted()
{
#if WITH_SERVER_CODE
    StartedPoiManager() = FWeakObjectPtr(reinterpret_cast<UObject*>(this));
    // Season 11 on: the volumes the world's data didn't place when the world was initialized, tried again now that the
    // calendar's levels have streamed in, and those in such levels themselves (RestorePoiVolumes: 13.00's barges).
    // InitializePoiManager (21.40 0x1491926E0) lists every volume whose EventsEnabledDuring holds, shaped or not, so these
    // are in AllPoiVolumes, and the loop below gives them to the tick.
    TArray<const AFortPoiVolume*> ShapelessOnGrid;
    for (const TWeakObjectPtr<AFortPoiVolume>& Weak : UnplacedVolumes())
    {
        if (const AFortPoiVolume* const Volume = Weak.Get())
        {
            ShapelessOnGrid.Add(Volume);
        }
    }
    if (UsesMapPoiData() && (UnplacedVolumes().Num() > 0 || (AFortPoiVolume::HasEventsEnabledDuring() && FallbackBoxes().Num() > 0)))
    {
        UE_LOG(LogFort, Log, TEXT("POI: the match starts; trying again the %d volumes not placed when the world was initialized, and any that streamed in since"), UnplacedVolumes().Num());
        AFortPoiVolume::RestorePoiVolumes(GetWorld());
        // The living world's areas at those places (13.00+: The Ark's, the Pirate Radio boat's).
        if (UFortAthenaLivingWorldManager* const LivingWorld = UFortAthenaLivingWorldManager::Get(this))
        {
            LivingWorld->PlaceVolumes(true);
        }
    }
    // InitalizePoiManger has run (HandleMatchHasStarted). It put a volume in SmallTickUpdatedPoi when ShouldTickUpdate
    // held: LargeGameVolume squared above the squared diagonal of the volume's actor bounds. The volumes Core shaped have
    // no registered component for those bounds, so their test is done again on their box.
    TArray<AFortPoiVolume*>& Volumes = AllPoiVolumes;
    TArray<AFortPoiVolume*>& SmallVolumes = SmallTickUpdatedPoi;
    // Season 11 only (UsesMapPoiData): 5.0 to 10.40's managers have LargePoiVolumes too, and keep Core's sort below.
    const bool bGrid = UsesMapPoiData() && HasPoiGrid();
    TArray<AFortPoiVolume*> LargeVolumes = bGrid ? LargePoiVolumes : TArray<AFortPoiVolume*>();
    int32_t Moved = 0;
    for (AFortPoiVolume* Volume : Volumes)
    {
        const FBox Box = Volume ? Volume->GetFallbackBox() : FBox();
        if (!Box.IsValid)
        {
            continue;
        }
        if (bGrid)
        {
            // 11.00 visits a large volume only through its grid cells, which BuildPOIGrid made from InitializePoiManager's
            // own sort. A volume it didn't put on the grid has to stay in the tick's list, whatever its size, or nothing
            // visits it. A small one placed only now (13.00's SlurpVat) was sorted by its stand-in's bounds: it goes to
            // the tick's list, as ShouldTickUpdate says of its box. Only one no cell holds may go: in both, the tick's 3D
            // test takes back the tags the cell gave. It had no shape when the cells were made, or its box misses their
            // height (BuildPOIGrid tests 50 either side of Z 0, 13.00 0x1E32300). A later rebuild reads LargePoiVolumes.
            // A large one whose box misses that height never gets a cell, so it goes too: 14.00's FortPoiVolume_Quest_BiFrostMarks
            // (Z 641 to 8935, #1232, Thor's quest_awakenings_hightowertapas_q02). Not a map POI: its shape is the column. Nor one
            // whose place is worked out: 12.41's five FrenzyFarmBarn boxes cover the whole farm, and a revive anywhere on it would
            // give the barn's feat.
            const float LargeGameVolume = Volume->LargeGameVolume;
            const bool bSmall = LargeGameVolume * LargeGameVolume > (Box.Max - Box.Min).SizeSquared();
            const bool bMissesCells = Box.Min.Z > 50.0f || Box.Max.Z < -50.0f;
            const auto* const By = PlacedBy().Find(Volume);
            const bool bOwnPlace = By && By->Trust == EPlaceTrust::BuildsOwn;
            const bool bInNoCell = bSmall ? bMissesCells || ShapelessOnGrid.Contains(Volume) : bMissesCells && bOwnPlace && !IsMapPoi(Volume);
            if (bInNoCell && LargeVolumes.Contains(Volume))
            {
                TArray<AFortPoiVolume*>& GridVolumes = Reflection::AccessMember<TArray<AFortPoiVolume*>>(this, Member_LargePoiVolumes);
                GridVolumes.RemoveSingle(Volume);
                LargeVolumes.RemoveSingle(Volume);
                ++Moved;
            }
            if (!LargeVolumes.Contains(Volume))
            {
                SmallVolumes.AddUnique(Volume);
            }
            continue;
        }
        const float LargeGameVolume = Volume->LargeGameVolume;
        const bool bShouldTickUpdate = LargeGameVolume * LargeGameVolume > (Box.Max - Box.Min).SizeSquared();
        for (int32_t Index = SmallVolumes.Num() - 1; Index >= 0; --Index)
        {
            if (SmallVolumes[Index] == Volume)
            {
                SmallVolumes.RemoveAt(Index);
            }
        }
        if (bShouldTickUpdate)
        {
            SmallVolumes.Add(Volume);
        }
    }
    UE_LOG(LogFort, Log, TEXT("POI: the match's POI manager has %d volumes, %d tested for Visit each tick%s (%d players a frame)"), Volumes.Num(), SmallVolumes.Num(),
        *(bGrid ? FString::Printf(L", %d on its grid, %d moved off it", LargeVolumes.Num(), Moved) : FString()), static_cast<int32_t>(MaxNumTestsPerFrame));
#endif
}

void AFortPoiManager::WatchInitialization(UWorld* World)
{
#if WITH_SERVER_CODE
    AFortPoiManager* Manager = World && FallbackBoxes().Num() > 0 ? GetMatchPoiManager(World) : nullptr;
    if (!Manager)
    {
        return;
    }

    // InitalizePoiManger (3.2 0xA29530) broadcasts nothing, and its ShouldTickUpdate (3.2 0xA3C3B0) reads the volume's
    // actor bounds (AActor::GetActorBounds: registered components only), which Core's shapes can't give without
    // registering the brush component, and so giving the volume the physics and render state its cooked-out one never
    // had. AFortGameModeAthena::HandleMatchHasStarted (3.2 0x9BE210, 5.30 0xBE6FF0, 5.40 0xBEEAD0) calls it, then hands
    // over to its super's (a tail call), whose AFortGameModeZone part broadcasts the game mode's OnHandleMatchHasStarted
    // (3.2 0xB950B6, 5.30 0xE291AF, 5.40 0xE32C7F): the volumes are listed by then, so the fix runs from there, once.
    AFortGameModeZone* GameMode = GameModeOf(World);
    if (HandleMatchHasStartedFunction && GameMode && AFortGameModeZone::HasOnHandleMatchHasStarted())
    {
        UE_LOG(LogFort, Log, TEXT("POI: %s lists the volumes when the match starts (%s's OnHandleMatchHasStarted)"), *Manager->GetName(), *GameMode->GetName());
        FMulticastScriptDelegate& MatchHasStarted = GameMode->OnHandleMatchHasStarted;
        MatchHasStarted.AddUniqueDynamic(Manager, HandleMatchHasStartedFunction->GetFName());
        return;
    }
    UE_LOG(LogFort, Log, TEXT("POI: %s lists the volumes when the match starts"), *Manager->GetName());
    CheckPoiManagerInitialization(FWeakObjectPtr(Manager));
#endif
}

DEFINE_FUNCTION(AFortPoiManager::execHandleMatchHasStarted)
{
    P_FINISH;
    P_NATIVE_BEGIN;
    // Once: the binding goes as it runs (the broadcast calls a copy of the list).
    AFortPoiManager* Manager = static_cast<AFortPoiManager*>(Context);
    if (AFortGameModeZone* GameMode = GameModeOf(Manager->GetWorld()))
    {
        FMulticastScriptDelegate& MatchHasStarted = GameMode->OnHandleMatchHasStarted;
        MatchHasStarted.RemoveDynamic(Manager, HandleMatchHasStartedFunction->GetFName());
    }
    Manager->HandleMatchHasStarted();
    P_NATIVE_END;
}

void AFortPoiManager::HookNatives()
{
    // The game mode's OnHandleMatchHasStarted calls it on the manager (an AFortPoiManager itself) through the class's
    // FuncMap. Its signature has no parameters.
    const UFunction* Signature = StaticClass() && AFortGameModeZone::HasOnHandleMatchHasStarted() && Finder::ResolveClassFunctionMap()
        ? AFortGameModeZone::StaticClass()->FindDelegateSignature(L"OnHandleMatchHasStarted") : nullptr;
    HandleMatchHasStartedFunction = Signature ? StaticClass()->AddNativeFunction(L"HandleMatchHasStarted", &execHandleMatchHasStarted, Signature) : nullptr;
}
