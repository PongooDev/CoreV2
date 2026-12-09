#include "pch.h"
#include "Athena/FortPoiVolume.h"
#include "Athena/AI/CoreAthenaBotManager.h"
#include "Athena/FortArenaCamera.h"
#include "Athena/FortControllerComponent_MapDiscoverability.h"
#include "Athena/FortGameStateAthena.h"
#include "Athena/FortInGameMapManager.h"
#include "Athena/FortPlaylistAthena.h"
#include "Athena/FortPoi_DiscoverableComponent.h"
#include "Athena/FortPoiManager.h"
#include "Building/BuildingContainer.h"
#include "Building/BuildingFoundation.h"
#include "Building/BuildingSMActor.h"
#include "Components/BrushComponent.h"
#include "Components/SceneComponent.h"
#include "Containers/Map.h"
#include "Containers/Set.h"
#include "Containers/UnrealString.h"
#include "Engine/Level.h"
#include "Engine/LevelStreaming.h"
#include "Engine/Texture2D.h"
#include "Engine/World.h"
#include "FortGameModeZone.h"
#include "FortWorldSettings.h"
#include "Finder.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Log.h"
#include "Math/Quat.h"
#include "Misc/CString.h"
#include "Misc/Char.h"
#include "Math/Transform.h"
#include "Natives.h"
#include "TimerManager.h"
#include "Templates/Casts.h"
#include "Templates/Sorting.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"
#include "UObject/WeakObjectPtr.h"

#include <cmath>
#include <format>
#include <string>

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
// - The landmarks no plot is tagged for are found in the running world (FindSeason11Landmark): the full map's discovery
//   mask region of the volume's DiscoverMinimapBitId, or the landmark's own actors on the island's terrain tiles. Each is
//   sized from its own CurrentFortPoiVolumeSize and stands over the landmark as its brush does over its origin.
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
    // A place in the world the data ties to a subject.
    struct FPlace
    {
        FString Name;
        FBox Box;
        // A plot's foundation: where it stands, and whether the world settings give it location tags.
        FVector Origin;
        bool bTagged = false;
        bool bFoundation = false;
    };

    // How a volume's place was found.
    struct FResolved
    {
        std::wstring Source;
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
    };

    bool IsNumber(const FString& Text)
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
    TArray<FString> Words(const FString& Name)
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
    bool ContainsSequence(const TArray<FString>& Haystack, const TArray<FString>& Needle)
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

    // What a volume's location tags say it is: the last word of a tag that isn't a number, and that number, if any
    // (Athena.Location.Meta.GasStation.03 -> GasStation, 3).
    struct FSubject
    {
        FString Name;
        int32_t Number = 0;
    };

    // The place a Season 11 volume's actor is named for: FortPoiVolume_POI_CampCod -> CampCod.
    FString NamedPlaceOf(const AFortPoiVolume* Volume)
    {
        const FString ActorName = Volume->GetName();
        int32_t Underscore = -1;
        return ActorName.FindLastChar(L'_', Underscore) ? ActorName.Mid(Underscore + 1) : FString();
    }

    FSubject SubjectOf(const AFortPoiVolume* Volume, bool bMapPoiData)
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
            if (Segments.Num() > 0 && IsNumber(Segments[Segments.Num() - 1]))
            {
                Subject.Number = FCString::Atoi(*Segments[Segments.Num() - 1]);
                Segments.RemoveAt(Segments.Num() - 1);
            }
            else if (bMapPoiData && Segments.Num() > 1 && Segments[Segments.Num() - 1].Len() == 1 && FChar::IsAlpha(Segments[Segments.Num() - 1][0]))
            {
                Subject.Number = static_cast<int32_t>(FChar::ToUpper(Segments[Segments.Num() - 1][0]) - L'A') + 1;
                Segments.RemoveAt(Segments.Num() - 1);
            }
            if (Segments.Num() > 0 && !Segments[Segments.Num() - 1].IsEmpty())
            {
                Subject.Name = Segments[Segments.Num() - 1];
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

    FBox ActorBox(AActor* Actor)
    {
        FVector Origin;
        FVector Extent;
        Actor->GetActorBounds(false, Origin, Extent);
        return FBox(Origin - Extent, Origin + Extent);
    }

    // The asset a streamed level instance was made from: "/Temp/Game/Athena/Maps/POI/Athena_POI_City_001_43" ->
    // "Athena_POI_City_001".
    FString LevelAssetName(const FString& LevelPackage)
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
    FBox PlotBox(ABuildingFoundation* Foundation, const FTransform& Transform)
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
        int32_t SizeX = 0;
        int32_t SizeY = 0;
        // The world width the map covers: MapWorldScale * MapLayerSize (AFortInGameMapManager).
        float MapWidth = 0.0f;
        bool bFlipYInput = true;
        // Why there is no mask, for the log.
        std::wstring Missing;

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

    // A streamed plot, with its level's asset name's words.
    struct FPlot
    {
        FPlace Place;
        TArray<FString> Words;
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
        std::wstring CameraSource;
        // 9.00+: the plots by the location tags the world settings give them.
        TMap<FName, TArray<FPlace>> TaggedPlots;
        // Every plot the world settings list, tagged or not, as a volume's shape was tested against them (FitToPlots).
        TArray<FMapPlot> MapPlots;
        // Season 11's sources are used (UsesMapPoiData).
        bool bMapPoiData = false;
        // Season 11: the actors of the island's terrain tiles, and the full map's discovery mask.
        TArray<FTerrainActor> Terrain;
        FDiscoveryMask Mask;
    };

    // Season 11's map discovery is the gate for the world settings' plot tags (see the top of this file).
    bool UsesMapPoiData()
    {
        return UFortControllerComponent_MapDiscoverability::IsAvailable() && AFortWorldSettings::HasBuildingFoundationTags();
    }

    // EngineDefines.h: half the world's size, the farthest a location can be from the origin on any axis.
    constexpr float HALF_WORLD_MAX = 1048576.0f;

    // A POI of Season 11's map: the volumes UFortControllerComponent_MapDiscoverability's init (0x...96B2D90, IDA
    // 13337) lists, those with a location tag under Athena.Location.POI or Athena.Location.UnnamedPOI.
    bool IsMapPoi(const AFortPoiVolume* Volume)
    {
        return Volume->LocationTags.GameplayTags.ContainsByPredicate([](const FGameplayTag& Tag)
        {
            const FString Name = Tag.TagName.ToString();
            return Name.StartsWith(L"Athena.Location.POI.", ESearchCase::CaseSensitive) || Name.StartsWith(L"Athena.Location.UnnamedPOI.", ESearchCase::CaseSensitive);
        });
    }

    void GatherPlots(UWorld* World, FWorldData& Data)
    {
        // By foundation name: where the world settings put that name, and its tags (a name repeats across sublevels).
        TMap<FName, TArray<int32_t>> PlotTags;
        TSet<int32_t> Untaken;
        AFortWorldSettings* Settings = AFortWorldSettings::HasBuildingFoundationTags() ? Cast<AFortWorldSettings>(reinterpret_cast<UObject*>(World->GetWorldSettings(false, false))) : nullptr;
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
            if (LevelToStream.IsNone())
            {
                continue;
            }
            const FString Name = LevelAssetName(LevelToStream.ToString());
            const FVector Location = Foundation->GetTransform().Translation;
            FPlace Plot{ Name, PlotBox(Foundation, Foundation->GetTransform()), Location };
            Plot.bFoundation = true;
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
            Data.Plots.Add({ Plot, Words(Name) });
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
    void GatherCameras(UWorld* World, FWorldData& Data)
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
                Data.CameraSource += (Data.CameraSource.empty() ? L"" : L", ") + std::wstring(*Path).substr(std::wstring(*Path).rfind(L'/') + 1);
            }
        }
    }

    void GatherTaggedActors(UWorld* World, const TSet<FString>& Subjects, FWorldData& Data)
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
    FString WorldPackageName(UWorld* World)
    {
        const UObject* Package = reinterpret_cast<UObject*>(World)->GetOutermost();
        return Package ? Package->GetName() : FString();
    }

    FString TerrainTilePrefix(UWorld* World)
    {
        const FString WorldPackage = WorldPackageName(World);
        int32_t Slash = -1;
        WorldPackage.FindLastChar(L'/', Slash);
        return WorldPackage.Mid(Slash + 1) + L"_Sub_";
    }

    // Season 11's terrain tiles: the loaded streaming levels named <persistent map>_Sub_<tile>.
    void GatherTerrain(UWorld* World, FWorldData& Data)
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

    // Season 11's discovery mask: <persistent map>_Minimap_Discoverabilty in the map's UI folder (11.00's
    // /Game/Athena/Apollo/Maps/UI/Apollo_Terrain_Minimap_Discoverabilty, the texture MF_DiscoverabilityPOIUnpack samples),
    // read on the CPU, with the in-game map's width as AFortInGameMapManager has it.
    void GatherDiscoveryMask(UWorld* World, FWorldData& Data)
    {
        FDiscoveryMask& Mask = Data.Mask;
        const FString WorldPackage = WorldPackageName(World);
        int32_t Slash = -1;
        WorldPackage.FindLastChar(L'/', Slash);
        const FString Name = WorldPackage.Mid(Slash + 1) + L"_Minimap_Discoverabilty";
        const FString Path = WorldPackage.Left(Slash < 0 ? INT_MAX : Slash) + L"/UI/" + Name + L"." + Name;
        UTexture2D* Texture = UTexture2D::StaticClass() ? LoadObject<UTexture2D>(nullptr, *Path, nullptr, static_cast<uint32_t>(LOAD_NoWarn | LOAD_Quiet)) : nullptr;
        Mask.Pixels = Texture ? Texture->GetTopMipBytes(Mask.SizeX, Mask.SizeY) : nullptr;
        if (!Mask.Pixels)
        {
            Mask.Missing = Texture ? std::format(L"{} has no one-byte top mip in memory", *Name) : std::format(L"no {}", *Path);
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
            Mask.Missing = std::format(L"no map width (MapWorldScale {}, MapLayerSize {})", MapWorldScale, MapLayerSize);
            return;
        }
        Log::Info(L"POI: {} ({} x {}) read; the map is {:.0f} wide (MapWorldScale {} x MapLayerSize {}), flipped: {}", *Name, Mask.SizeX, Mask.SizeY, Mask.MapWidth,
            MapWorldScale, MapLayerSize, Mask.bFlipYInput);
    }

    // The terrain actors of a class (by its name), on one tile when Tile is given.
    TArray<const FTerrainActor*> TerrainActorsOf(const FWorldData& Data, const FString& ClassName, const FString& Tile = FString())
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

    const FTerrainActor* Highest(const TArray<const FTerrainActor*>& Actors)
    {
        const FTerrainActor* Top = nullptr;
        for (const FTerrainActor* Terrain : Actors)
        {
            Top = !Top || Terrain->Location.Z > Top->Location.Z ? Terrain : Top;
        }
        return Top;
    }

    float MedianZ(const TArray<const FTerrainActor*>& Actors)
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
    FVector MiddleOnLowest(const TArray<const FTerrainActor*>& Actors)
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
    int32_t DiscoverMinimapBitIdOf(const AFortPoiVolume* Volume)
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
    bool FindTileSummit(const FWorldData& Data, const FString& Tile, FVector& OutSummit)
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
    bool FindMaskRegionLandmark(const AFortPoiVolume* Volume, const FString& Key, const FSubject& Subject, const FWorldData& Data, FVector& OutLocation, std::wstring& OutSource)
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
            OutSource = std::format(L"discovery mask region {} ({} pixels), {} of the {} terrain actors in it", BitId, Count,
                TopFlag ? L"the highest climbing flag" : L"its middle on the median height", Inside.Num());
            return true;
        }

        const std::wstring Why = Mask.Pixels ? std::format(L"region {} is empty", BitId) : Mask.Missing;
        const TArray<const FTerrainActor*> Fallback = bMountain ? TerrainActorsOf(Data, L"Soccer_Corner_Flag_C", Subject.Name.Mid(5))
            : TerrainActorsOf(Data, L"Apollo_Forest_Stump_01_C");
        if (Fallback.Num() == 0)
        {
            return false;
        }
        OutLocation = bMountain ? Highest(Fallback)->Location : MiddleOnLowest(Fallback);
        OutLocation.Z = bMountain ? OutLocation.Z : MedianZ(Fallback);
        OutSource = std::format(L"{} of {} {} (no discovery mask: {})", bMountain ? L"the highest" : L"the middle", Fallback.Num(),
            bMountain ? L"climbing flags on its tile" : L"tree stumps", Why);
        return true;
    }

    // A Season 11 landmark no plot is tagged for (11.00's eight UnnamedPOI volumes), found in the running world: where
    // it stands (X, Y and the ground or summit Z) and what that came from. The volumes' own shapes and places are cooked
    // out, so each source is the landmark itself.
    bool FindSeason11Landmark(const AFortPoiVolume* Volume, const FSubject& Subject, const FWorldData& Data, FVector& OutLocation, std::wstring& OutSource)
    {
        const FString Key = Subject.Name.ToLower();
        // The mountains named for their terrain tile: the volume is 40 m wide, so it stands on the summit itself, not on the
        // props near it (11.11: Mount F8's highest flag is 2,500 from its summit, Mount H7's highest snow effect 3,100).
        if (Key.Len() == 7 && Key.StartsWith(L"mount", ESearchCase::CaseSensitive) && FindTileSummit(Data, Subject.Name.Mid(5), OutLocation))
        {
            OutSource = std::format(L"the landscape's highest point on tile {}", *Subject.Name.Mid(5));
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
            OutSource = Top ? std::format(L"the highest of {} summit snow effects on tile {} ({})", Snow.Num(), *Top->Tile, Top->Actor->GetName().ToStdString()) : std::wstring();
            return Top != nullptr;
        }
        // Mount Kay, the island's highest point: the flagpole (and chest) on its summit, the highest flagpole.
        if (Key.Equals(L"tallestmountain"))
        {
            const TArray<const FTerrainActor*> Poles = TerrainActorsOf(Data, L"Apollo_Flagpole_01_C");
            const FTerrainActor* Top = Highest(Poles);
            OutLocation = Top ? Top->Location : FVector();
            OutSource = Top ? std::format(L"the highest of {} flagpoles (tile {})", Poles.Num(), *Top->Tile) : std::wstring();
            return Top != nullptr;
        }
        // The lone armchair on its rock pillar, the only one on the terrain.
        if (Key.Equals(L"chair"))
        {
            const TArray<const FTerrainActor*> Chairs = TerrainActorsOf(Data, L"Athena_Prop_Living_EasyChair_02_C");
            const FTerrainActor* Top = Highest(Chairs);
            OutLocation = Top ? Top->Location : FVector();
            OutSource = Top ? std::format(L"the armchair Athena_Prop_Living_EasyChair_02 (tile {}, {} on the terrain)", *Top->Tile, Chairs.Num()) : std::wstring();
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
            OutSource = Bobs.Num() > 0 ? std::format(L"the middle of {} Bob-faced shipping containers (tile {})", Bobs.Num(), *Bobs[0]->Tile) : std::wstring();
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
            OutSource = Truck ? std::format(L"the container semi truck {:.0f} from a Cap'n Carp sign (tile {})", Nearest, *Truck->Tile) : std::wstring();
            return Truck != nullptr;
        }
        // The boat launch: the boat dock plot the world settings give no location tags (the other one is Canoe Rentals').
        if (Key.Equals(L"boatlaunch"))
        {
            TArray<const FPlace*> Docks;
            for (const auto& [Plot, PlotWords] : Data.Plots)
            {
                if (!Plot.bTagged && Plot.Name.Contains(L"BoatDock", ESearchCase::CaseSensitive))
                {
                    Docks.Add(&Plot);
                }
            }
            OutLocation = Docks.Num() > 0 ? Docks[0]->Origin : FVector();
            OutSource = Docks.Num() > 0 ? std::format(L"the boat dock plot without location tags ({}, {} of them)", *Docks[0]->Name, Docks.Num()) : std::wstring();
            return Docks.Num() > 0;
        }
        return false;
    }

    // Of matches that are the same place (one's centre inside the other), keeps the innermost.
    TArray<FPlace> Innermost(const TArray<FPlace>& Places)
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

    void SortByPosition(TArray<FPlace>& Places)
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
    TArray<FCamera> CameraCluster(const TArray<FCamera>& Cameras)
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
    bool NamesSubject(const TArray<FString>& NameWords, const TArray<FString>& SubjectWords)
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

    // How many separate groups the places make: places whose boxes come within Margin of each other are one group.
    int32_t CountPlaceGroups(const TArray<FPlace>& Places, float Margin)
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
        int32_t Groups = 0;
        for (int32_t Index = 0; Index < Places.Num(); ++Index)
        {
            Groups += Group[Index] == Index ? 1 : 0;
        }
        return Groups;
    }

    std::wstring Describe(const FVector& V)
    {
        return std::format(L"({:.0f}, {:.0f}, {:.0f})", V.X, V.Y, V.Z);
    }

    bool HasTagUnder(const AFortPoiVolume* Volume, const wchar_t* Parent)
    {
        return Volume->LocationTags.GameplayTags.ContainsByPredicate([Parent](const FGameplayTag& Tag) { return Tag.TagName.ToString().StartsWith(Parent, ESearchCase::CaseSensitive); });
    }

    // Whether a plot is a tile of the island's terrain, not a place on it: <persistent map>_Sub_A1 (Season 11), Sublevel_X0Y0
    // (the maps before it).
    bool IsTerrainTile(const FWorldData& Data, const FPlace& Place)
    {
        return Place.Name.StartsWith(L"Sublevel_X", ESearchCase::CaseSensitive) || Place.Name.StartsWith(*TerrainTilePrefix(Data.World), ESearchCase::CaseSensitive);
    }

    // The plots the world settings tag with the volume's location tags.
    void AddTaggedPlots(const AFortPoiVolume* Volume, const FWorldData& Data, FResolved& Resolved)
    {
        for (const FGameplayTag& Tag : Volume->LocationTags.GameplayTags)
        {
            if (const TArray<FPlace>* Plots = Data.TaggedPlots.Find(Tag.TagName))
            {
                // With plots of two tags, neither tag's plots say where the volume ends (FitToPlots).
                Resolved.PlotTag = Resolved.Places.Num() == 0 ? Tag.TagName : FName();
                Resolved.Places.Append(*Plots);
                Resolved.Source += std::format(L"{}the plots the world settings tag {}", Resolved.Source.empty() ? L"" : L" and ", Tag.TagName.ToStdString());
            }
        }
        Resolved.bFromMapData = Resolved.Places.Num() > 0;
    }

    // The spread of the arena cameras named for a volume, without the odd one out. Returns the first one's name.
    FString FindCameras(const AFortPoiVolume* Volume, const TArray<FString>& SubjectWords, const FWorldData& Data, FBox& OutSpread, std::wstring& OutSource)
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
        OutSource = std::format(L"{} of {} arena cameras ({})", Cluster.Num(), Named.Num(), Data.CameraSource);
        return Cluster[0].Name;
    }

    // Finds where the data puts a volume, or says why it can't (Reason).
    FResolved Resolve(const AFortPoiVolume* Volume, const FSubject& Subject, const FWorldData& Data, std::wstring& Reason)
    {
        FResolved Resolved;
        const FString Key = Subject.Name.ToLower();
        TArray<FString> SubjectWords = Words(Subject.Name);
        // TheBlock is named for its block: "the" names 8.x's and 9.x's TheFarmstead plots, across the island from it.
        if (SubjectWords.Num() > 1 && SubjectWords[0] == L"the")
        {
            SubjectWords.RemoveAt(0);
        }

        // Before Season 11 a biome's plots come last: 9.00's two jungles share their tag, so it doesn't say which is which,
        // and its desert, jungle and lava plots have the biome in their name.
        const bool bNameFirst = !Data.bMapPoiData && HasTagUnder(Volume, L"Athena.Location.Biome.");
        if (!bNameFirst)
        {
            AddTaggedPlots(Volume, Data, Resolved);
        }
        if (const FString NamedPlace = Data.bMapPoiData && Resolved.Places.Num() == 0 ? NamedPlaceOf(Volume).ToLower() : FString(); NamedPlace.Len() > 1 && !IsNumber(NamedPlace))
        {
            for (const TPair<FName, TArray<FPlace>>& Plots : Data.TaggedPlots)
            {
                const FString Tag = Plots.Key.ToString();
                int32_t Dot = -1;
                Tag.FindLastChar(L'.', Dot);
                if (Tag.Mid(Dot + 1).ToLower().Equals(NamedPlace))
                {
                    Resolved.Places.Append(Plots.Value);
                    Resolved.PlotTag = Plots.Key;
                    Resolved.Source = std::format(L"its name: the plots the world settings tag {}", *Tag);
                    break;
                }
            }
        }
        if (Resolved.Places.Num() > 0)
        {
            Resolved.bFromMapData = true;
            std::wstring CameraSource;
            FindCameras(Volume, SubjectWords, Data, Resolved.Cameras, CameraSource);
            return Resolved;
        }

        // Season 11's landmarks are its UnnamedPOI volumes (Athena.Location.UnnamedPOI.MountF8).
        const bool bLandmark = Data.bMapPoiData && Volume->LocationTags.GameplayTags.ContainsByPredicate(
            [](const FGameplayTag& Tag) { return Tag.TagName.ToString().StartsWith(L"Athena.Location.UnnamedPOI.", ESearchCase::CaseSensitive); });
        FVector Landmark;
        std::wstring LandmarkSource;
        if (bLandmark && FindSeason11Landmark(Volume, Subject, Data, Landmark, LandmarkSource))
        {
            Resolved.Places.Add({ L"Season 11 landmark", FBox(Landmark, Landmark) });
            Resolved.Source = std::format(L"{} at {}", LandmarkSource, Describe(Landmark));
            Resolved.bFromLandmark = true;
            return Resolved;
        }

        if (const TArray<FPlace>* Tagged = Data.TaggedActors.Find(Key); Tagged && Tagged->Num() > 0)
        {
            Resolved.Source = std::format(L"actors tagged *.{}", *Subject.Name);
            Resolved.Places = *Tagged;
        }

        if (Resolved.Places.Num() == 0)
        {
            std::wstring CameraSource;
            const FString First = FindCameras(Volume, SubjectWords, Data, Resolved.Cameras, CameraSource);
            if (Resolved.Cameras.IsValid)
            {
                // The cameras are somewhere in their place, not around it: its width is the plots' their middle stands in (6.21:
                // Tilted Towers' Athena_POI_City_001). Their height is kept, the volumes reach far above and below the plots.
                FBox Place = Resolved.Cameras;
                const FVector Middle = Place.GetCenter();
                FBox Held;
                for (const auto& [Plot, PlotWords] : Data.Plots)
                {
                    if (!IsTerrainTile(Data, Plot) && Middle.X > Plot.Box.Min.X && Middle.X < Plot.Box.Max.X && Middle.Y > Plot.Box.Min.Y && Middle.Y < Plot.Box.Max.Y)
                    {
                        Held += Plot.Box;
                        CameraSource += std::format(L" in {}", *Plot.Name);
                    }
                }
                if (Held.IsValid)
                {
                    Place = FBox(FVector(Held.Min.X, Held.Min.Y, Place.Min.Z), FVector(Held.Max.X, Held.Max.Y, Place.Max.Z));
                }
                Resolved.Source = CameraSource;
                Resolved.Places.Add({ First, Place });
                Resolved.bFromCameras = true;
            }
        }

        if (Resolved.Places.Num() == 0 && SubjectWords.Num() > 0)
        {
            // An unnumbered volume whose name has several words takes the plots named by all of them when there are any:
            // 11.00's *power* plots are power towers across the map as well as Steamy Stacks' Apollo_POI_Power_Plant.
            TArray<FPlace> Plots;
            TArray<FPlace> FullyNamed;
            for (const auto& [Plot, PlotWords] : Data.Plots)
            {
                if (PlotWords.Contains(SubjectWords[0]))
                {
                    Plots.Add(Plot);
                    if (Subject.Number == 0 && SubjectWords.Num() > 1 && NamesSubject(PlotWords, SubjectWords))
                    {
                        FullyNamed.Add(Plot);
                    }
                }
            }
            const bool bFullyNamed = FullyNamed.Num() > 0;
            Resolved.Places = Innermost(bFullyNamed ? FullyNamed : Plots);
            if (Resolved.Places.Num() > 0)
            {
                std::wstring Pattern = SubjectWords[0].ToStdString();
                for (int32_t Index = 1; bFullyNamed && Index < SubjectWords.Num(); ++Index)
                {
                    Pattern += L"*" + SubjectWords[Index].ToStdString();
                }
                Resolved.Source = std::format(L"plots of levels named *{}*", Pattern);
            }
        }

        // A named location whose own level has its other word: Paradise Palms' Athena_POI_Palms_001, Flush Factory's
        // Athena_POI_ToiletFactory_001, the Tomato Temple's Athena_POI_Temple_001.
        if (Resolved.Places.Num() == 0 && Subject.Number == 0 && SubjectWords.Num() > 1 && HasTagUnder(Volume, L"Athena.Location.POI."))
        {
            for (const auto& [Plot, PlotWords] : Data.Plots)
            {
                if (PlotWords.Contains(FString(L"poi")) && PlotWords.Contains(SubjectWords[SubjectWords.Num() - 1]))
                {
                    Resolved.Places.Add(Plot);
                }
            }
            Resolved.Places = Innermost(Resolved.Places);
            Resolved.Source = std::format(L"plots of levels named *POI*{}*", *SubjectWords[SubjectWords.Num() - 1]);
        }

        if (Resolved.Places.Num() == 0 && bNameFirst)
        {
            Resolved.Source.clear();
            AddTaggedPlots(Volume, Data, Resolved);
            if (Resolved.Places.Num() > 0)
            {
                return Resolved;
            }
        }

        if (Resolved.Places.Num() == 0)
        {
            Reason = std::format(L"no actor tagged *.{}, no arena camera named {} and no streamed level named *{}*", *Subject.Name, *Subject.Name, SubjectWords.Num() == 0 ? *Subject.Name : *SubjectWords[0]);
            return Resolved;
        }
        if (Subject.Number > 0)
        {
            SortByPosition(Resolved.Places);
            if (Subject.Number > Resolved.Places.Num())
            {
                Reason = std::format(L"number {} but the {} give only {} places", Subject.Number, Resolved.Source, Resolved.Places.Num());
                Resolved.Places.Empty();
                return Resolved;
            }
            const int32_t Count = Resolved.Places.Num();
            FPlace Numbered = Resolved.Places[Subject.Number - 1];
            Resolved.Places.Empty();
            Resolved.Places.Add(Numbered);
            Resolved.Source += std::format(L", no. {} of {} by position", Subject.Number, Count);
        }
        return Resolved;
    }

    // How much a volume's saved size (CurrentFortPoiVolumeSize) is larger than its brush: the brush component's scale, which
    // the cook took with the component. 1 without a saved size (before 10.0) or a brush. A scale that isn't the same on
    // every axis comes out as their mean.
    float BrushScaleOf(const AFortPoiVolume* Volume, const FVector& BrushExtent)
    {
        const float Size = Volume->CurrentFortPoiVolumeSize;
        const float BrushSize = 4.0f * BrushExtent.SizeSquared();
        return Size > 0.0f && BrushSize > 0.0f ? FMath::Sqrt(Size / BrushSize) : 1.0f;
    }

    // Where a volume of this half size stands so that it holds the plots the world settings tag with Tag and no other. The
    // tags were baked from the volumes: a plot has a volume's tag when its foundation's location was inside it. 11.11's map
    // proves it: each of its named places and landmarks with tagged plots has such a spot at its own size, some only a few
    // metres wide. It is the one nearest InOutCentre, the middle of the plots (10.x's volumes, whose brushes the server assets
    // have, are mostly within 20 m of it). False when there is none (the biomes, which aren't boxes).
    bool FitToPlots(const FWorldData& Data, const FName& Tag, const FVector& Extent, FVector& InOutCentre)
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
    ptrdiff_t ModelBoundsOffset(const TArray<const UObject*>& Models)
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
                Log::Info(L"POI: UModel::Bounds at +0x{:X} (checked on {} brushes)", At, Models.Num());
                break;
            }
        }
        return Offset;
    }

    // The boxes Core gave its volumes, for the manager's tick list and the log.
    TMap<const AFortPoiVolume*, FBox>& FallbackBoxes()
    {
        static TMap<const AFortPoiVolume*, FBox> Boxes;
        return Boxes;
    }

    // The body setups Core gave the volumes, and the world they were made for.
    TArray<UBodySetup*>& PoiBodySetups()
    {
        static TArray<UBodySetup*> BodySetups;
        return BodySetups;
    }

    FWeakObjectPtr& PoiWorld()
    {
        static FWeakObjectPtr World;
        return World;
    }

    // A new world (the server's map reload after a match): the last world's volumes are gone, so are their boxes (a
    // new volume can take a freed one's address), and their body setups are let go.
    void ForgetPoiVolumesOf(UWorld* World)
    {
        if (PoiWorld().Get() == reinterpret_cast<UObject*>(World))
        {
            return;
        }
        if (PoiBodySetups().Num() > 0)
        {
            Log::Info(L"POI: a new world; the last one's {} volume shapes are let go", PoiBodySetups().Num());
        }
        for (UBodySetup* BodySetup : PoiBodySetups())
        {
            BodySetup->RemoveFromRoot();
        }
        PoiBodySetups().Empty();
        FallbackBoxes().Empty();
        PoiWorld() = FWeakObjectPtr(reinterpret_cast<UObject*>(World));
    }

    // 3.5's AFortPoiVolume::CheckPawnOverlap (3.5.1 0xA44FA0, from AFortPoiManager's tick, 0xA74120) tests the pawn's
    // bounds against the volume's BrushComponent's Bounds (0xA687C0) before PoiCollisionComp's overlap test, without
    // checking the component: with the brush component cooked out, the server crashed reading null's Bounds as soon as a
    // player's pawn was on the map (#262). The volume gets the component it was saved with, unregistered (no physics or
    // render state, as the shape is PoiCollisionComp's), with BodySetup and Bounds for its shape. 3.0 to 3.3 never read it.
    void GiveBrushComponent(AFortPoiVolume* Volume, UBodySetup* BodySetup, const FBoxSphereBounds& Bounds)
    {
        if (UBrushComponent* BrushComponent = NewObject<UBrushComponent>(reinterpret_cast<UObject*>(Volume), UBrushComponent::StaticClass(), FName(L"BrushComponent0")))
        {
            BrushComponent->BrushBodySetup = BodySetup;
            BrushComponent->GetBounds() = Bounds;
            Volume->BrushComponent = BrushComponent;
        }
    }

    // A volume Core couldn't place covers nothing, but the manager still ticks it, so it needs a component too: bounds of no
    // size far below the map, which no pawn's bounds reach, so the test ends there (3.5.1 crashed on 50v50 v2's join with
    // the quest volumes the world's data names no place for). No body setup: nothing past the bounds test runs.
    void GiveUnplacedBrushComponent(AFortPoiVolume* Volume)
    {
        FBoxSphereBounds Nowhere;
        Nowhere.Origin = FVector(0.0f, 0.0f, -1000000.0f);
        GiveBrushComponent(Volume, nullptr, Nowhere);
    }

    // Does what AFortPoiVolume::PostInitializeComponents does with a brush component, with Box for its shape.
    bool InitPoiBody(AFortPoiVolume* Volume, const FBox& Box)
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
        FKBoxElem& Elem = BodySetup->AggGeom.BoxElems.AddDefaulted();
        const FVector Size = Box.Max - Box.Min;
        Elem.X = Size.X;
        Elem.Y = Size.Y;
        Elem.Z = Size.Z;

        FTransform Transform;
        Transform.Translation = Box.GetCenter();
        PoiCollisionComp->PoiBodyInstance.InitBody(BodySetup, Transform, PoiCollisionComp, nullptr);

        // AVolume::GetBounds (11.00 CL-9562734 0x36E4520) asks the brush component's CalcBounds, which (0x3148EC0) takes
        // the brush body setup's shapes where they lie and ignores the component's transform. With the body's own setup
        // (box at the origin) every volume's bounds sat at the world origin, so the Phoebe bus drop's volume lookup by a
        // squad leader's marker (UFortServerBotManagerAthena, 0x13BEE80) never found the volume. The brush component gets
        // its own setup with the box where the volume is. Only on builds running Epic's bots, the ones that read it.
        UBodySetup* BrushBodySetup = BodySetup;
        if (FCoreAthenaBotManager::HasNativePlayerBots())
        {
            if (UBodySetup* Placed = NewObject<UBodySetup>(TransientPackage, UBodySetup::StaticClass()))
            {
                Placed->AddToRoot();
                PoiBodySetups().Add(Placed);
                FKBoxElem& PlacedElem = Placed->AggGeom.BoxElems.AddDefaulted();
                PlacedElem.Center = Box.GetCenter();
                PlacedElem.X = Size.X;
                PlacedElem.Y = Size.Y;
                PlacedElem.Z = Size.Z;
                BrushBodySetup = Placed;
            }
        }
        GiveBrushComponent(Volume, BrushBodySetup, FBoxSphereBounds(Box));
        return true;
    }

    // ECollisionShape::Sphere's FCollisionShape (4.20: the shape type, then the box's three floats or the radius).
    struct FCollisionShapeSphere
    {
        int32_t ShapeType = 2;
        float Radius = 0.0f;
        float Unused[2] = {};
    };

    // UFortPoiCollisionComponent's OverlapComponent override (3.0 0x9FA6C0, slot 0xFC): sub rsp; add rcx,
    // PoiBodyInstance; ...; call FBodyInstance::OverlapTest. The slot CheckPawnOverlap and GetTagsForPawnLocation call.
    int32_t OverlapComponentIndex(UFortPoiCollisionComponent* Component)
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
            if (Finder::IsReadable(Code, 16) && Code[0] == 0x48 && Code[1] == 0x83 && Code[2] == 0xEC && Code[4] == 0x48 && Code[5] == 0x81 && Code[6] == 0xC1
                && *reinterpret_cast<const int32_t*>(Code + 7) == BodyOffset)
            {
                Index = Slot;
            }
        }
        return Index;
    }

    // Asks the volume's PoiCollisionComp, as CheckPawnOverlap does, whether a 50 cm sphere at Location overlaps it.
    bool OverlapsPoint(AFortPoiVolume* Volume, const FVector& Location)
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
}

std::wstring AFortPoiVolume::DescribeLocationTags() const
{
    std::wstring Tags;
    for (const FGameplayTag& Tag : LocationTags.GameplayTags)
    {
        Tags += (Tags.empty() ? L"" : L", ") + Tag.TagName.ToStdString();
    }
    return Tags.empty() ? std::wstring(L"no tags") : Tags;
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
    const FBox Box = GetFallbackBox();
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
        Log::Info(L"POI: {} ({}) takes its box as its actor bounds: centre {}, extent {}", GetName().ToStdString(), DescribeLocationTags(), Describe(Origin), Describe(Extent));
    }
    return Box.IsInside(Origin);
}

bool AFortPoiVolume::FindTaggedLocation(UWorld* World, const FGameplayTag& Tag, FVector& OutLocation)
{
#if WITH_SERVER_CODE
    if (!World || !StaticClass() || Tag.TagName.IsNone())
    {
        return false;
    }
    float LargestArea = -1.0f;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, StaticClass()))
    {
        AFortPoiVolume* const Volume = static_cast<AFortPoiVolume*>(Actor);
        if (!Volume || !Volume->LocationTags.GameplayTags.Contains(Tag))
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

int32_t AFortPoiVolume::RestorePoiVolumes(UWorld* World)
{
#if WITH_SERVER_CODE
    UClass* VolumeClass = World ? StaticClass() : nullptr;
    if (!VolumeClass || !Finder::ResolvePoiVolumeLive())
    {
        return 0;
    }
    ForgetPoiVolumesOf(World);

    int32_t Epics = 0;
    TArray<AFortPoiVolume*> Shapeless;
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, VolumeClass))
    {
        AFortPoiVolume* Volume = static_cast<AFortPoiVolume*>(Actor);
        if (!Volume || FallbackBoxes().Contains(Volume))
        {
            continue;
        }
        if (Volume->GetBrushComponent())
        {
            ++Epics;
            Log::Info(L"POI: {} ({}) has its brush (server assets): Epic's own shape, no fallback", Volume->GetName().ToStdString(), Volume->DescribeLocationTags());
            continue;
        }
        Shapeless.Add(Volume);
    }
    if (Shapeless.Num() == 0)
    {
        Log::Info(L"POI: no volume lacks its brush ({} with Epic's)", Epics);
        return 0;
    }

    const bool bMapPoiData = UsesMapPoiData();
    TArray<const UObject*> Models;
    // Lower case, so FString's case-insensitive set holds what a case-sensitive one would.
    TSet<FString> Subjects;
    for (AFortPoiVolume* Volume : Shapeless)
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

    FWorldData Data;
    Data.World = World;
    Data.bMapPoiData = bMapPoiData;
    GatherPlots(World, Data);
    GatherCameras(World, Data);
    GatherTaggedActors(World, Subjects, Data);
    if (bMapPoiData)
    {
        GatherTerrain(World, Data);
        GatherDiscoveryMask(World, Data);
        Log::Info(L"POI: {} actors on the terrain tiles; discovery mask {}", Data.Terrain.Num(), Data.Mask.Pixels ? std::wstring(L"read") : L"missing: " + Data.Mask.Missing);
    }
    Log::Info(L"POI: {} volumes without a brush; the world has {} streamed plots ({} location tags on them from the world settings), {} arena cameras ({}), and {} actors tagged with a volume's subject",
        Shapeless.Num(), Data.Plots.Num(), Data.TaggedPlots.Num(), Data.Cameras.Num(), Data.CameraSource.empty() ? L"none found" : Data.CameraSource.c_str(),
        [&Data]() { int32_t Count = 0; for (const auto& [Leaf, Places] : Data.TaggedActors) Count += Places.Num(); return Count; }());

    TArray<FVector> Containers;
    for (AActor* Container : UGameplayStatics::GetAllActorsOfClass(World, ABuildingContainer::StaticClass()))
    {
        Containers.Add(Container->GetTransform().Translation);
    }

    int32_t Shaped = 0;
    int32_t Unplaced = 0;
    int32_t Overlapping = 0;
    for (AFortPoiVolume* Volume : Shapeless)
    {
        const std::wstring Name = Volume->GetName().ToStdString();
        const FSubject Subject = SubjectOf(Volume, bMapPoiData);
        std::wstring Reason = L"its location tags name nothing";
        const FResolved Resolved = Subject.Name.IsEmpty() ? FResolved() : Resolve(Volume, Subject, Data, Reason);
        if (Resolved.Places.Num() == 0)
        {
            ++Unplaced;
            GiveUnplacedBrushComponent(Volume);
            Log::Warning(L"POI: {} ({}) not placed: {}", Name, Volume->DescribeLocationTags(), Reason);
            continue;
        }

        // The brush's size (UModel bounds, at scale 1), or what the volume covers where that is larger.
        FVector BrushOrigin;
        FVector BrushExtent;
        const UObject* Model = reinterpret_cast<const UObject*>(static_cast<UModel*>(Volume->Brush));
        if (BoundsOffset >= 0 && Model)
        {
            const float* Bounds = reinterpret_cast<const float*>(reinterpret_cast<const uint8_t*>(Model) + BoundsOffset);
            BrushOrigin = FVector(Bounds[0], Bounds[1], Bounds[2]);
            BrushExtent = FVector(Bounds[3], Bounds[4], Bounds[5]);
        }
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
        std::wstring PlaceNames;
        for (const FPlace& Place : Resolved.Places)
        {
            const bool bPoint = bTilesArePoints && IsTerrainTile(Data, Place);
            if (bPoint && !bOnlyTiles)
            {
                continue;
            }
            Covered += bPoint ? FBox(Place.Origin, Place.Origin) : Place.Box;
            PlaceNames += PlaceNames.empty() ? L"" : L" + ";
            PlaceNames += *Place.Name;
        }
        const FVector Reach = Covered.GetExtent();

        // Places in separate groups, together more than twice the volume's own size, aren't one place: the data matched
        // the subject's word in unrelated places (11.00's PowerDam and BoatLaunch over every *power* and *boat* plot,
        // Chair over every fast-food chair). One box over them all covered most of the map, so landing anywhere visited
        // those locations, completed their Quest_S11_W01a discovery objectives and revealed them on the map.
        const bool bBrushKnown = BrushExtent.X > 0.0f && BrushExtent.Y > 0.0f;
        const bool bBeyondBrush = !bBrushKnown || Reach.X > BrushExtent.X * 2.0f || Reach.Y > BrushExtent.Y * 2.0f;
        const int32_t Groups = Resolved.Places.Num() > 1 && bBeyondBrush && !Resolved.bFromMapData ? CountPlaceGroups(Resolved.Places, bBrushKnown ? FMath::Max(BrushExtent.X, BrushExtent.Y) : 0.0f) : 1;
        if (Groups > 1)
        {
            ++Unplaced;
            GiveUnplacedBrushComponent(Volume);
            Log::Warning(L"POI: {} ({}) not placed: the {} give {} places in {} groups over {:.0f} x {:.0f}, beyond its brush {}", Name, Volume->DescribeLocationTags(), Resolved.Source,
                Resolved.Places.Num(), Groups, Reach.X * 2.0f, Reach.Y * 2.0f, bBrushKnown ? Describe(BrushExtent) : std::wstring(L"(unknown)"));
            continue;
        }
        FVector Extent(FMath::Max(BrushExtent.X, Reach.X), FMath::Max(BrushExtent.Y, Reach.Y), BrushExtent.Z > 0.0f ? BrushExtent.Z : FMath::Max(Reach.Z, 1000.0f));
        FVector Centre = Covered.GetCenter();
        const float BrushScale = BrushScaleOf(Volume, BrushExtent);
        const FVector OwnExtent = BrushExtent * BrushScale;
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
        if (Resolved.bFromLandmark)
        {
            // At its own size, standing over the landmark as the brush stands over the volume's origin (the mountains' brushes
            // reach 20,376 below and 4,940 above it). Without the brush's bounds: the cube of that size.
            const float CubeHalf = FMath::Sqrt(FMath::Max(static_cast<float>(Volume->CurrentFortPoiVolumeSize), 0.0f) / 12.0f);
            const FVector Half = bBrushKnown ? OwnExtent : FVector(CubeHalf, CubeHalf, CubeHalf);
            const FVector Landmark = Resolved.Places[0].Box.Min;
            const float MidZ = Landmark.Z + BrushOrigin.Z * BrushScale;
            Box = FBox(FVector(Landmark.X - Half.X, Landmark.Y - Half.Y, MidZ - Half.Z), FVector(Landmark.X + Half.X, Landmark.Y + Half.Y, MidZ + Half.Z));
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
        if (!InitPoiBody(Volume, Shape))
        {
            ++Unplaced;
            GiveUnplacedBrushComponent(Volume);
            Log::Warning(L"POI: {} ({}) couldn't be given a body", Name, Volume->DescribeLocationTags());
            continue;
        }
        FallbackBoxes().FindOrAdd(Volume) = Box;
        ++Shaped;

        // What the manager's overlap test now says: inside at the box's centre, outside well above it (beside a column).
        const bool bInside = OverlapsPoint(Volume, Box.GetCenter());
        const FVector Outside = bColumn ? FVector(Shape.Max.X + 10000.0f, Box.GetCenter().Y, Box.GetCenter().Z)
                                        : Box.GetCenter() + FVector(0, 0, (Box.Max.Z - Box.Min.Z) + 10000.0f);
        const bool bAbove = OverlapsPoint(Volume, Outside);
        Overlapping += bInside && !bAbove ? 1 : 0;

        int32_t ContainersInside = 0;
        for (const FVector& Location : Containers)
        {
            ContainersInside += Box.IsInside(Location) ? 1 : 0;
        }
        Log::Info(L"POI: {} at {} - {} from {}: {} (brush {}; {} containers inside{}{}{})", Volume->DescribeLocationTags(), Describe(Box.Min), Describe(Box.Max), Resolved.Source,
            PlaceNames, BoundsOffset >= 0 ? Describe(BrushExtent) : std::wstring(L"unknown"), ContainersInside, bShouldTickUpdate ? L", Visit" : L"",
            bColumn ? L", any height" : L"", bInside && !bAbove ? L"" : L", OVERLAP TEST FAILED");
    }
    Log::Info(L"POI: {} volumes placed from the world's data ({} of {} pass the overlap test), {} with Epic's brush, {} not placed", Shaped, Overlapping, Shaped, Epics, Unplaced);
    return Shaped;
#else
    return 0;
#endif
}

AFortPoiManager* AFortPoiManager::Get(UWorld* World)
{
    for (AActor* Actor : UGameplayStatics::GetAllActorsOfClass(World, StaticClass()))
    {
        return static_cast<AFortPoiManager*>(Actor);
    }
    return nullptr;
}

namespace
{
    // The fallback where the game mode's OnHandleMatchHasStarted can't call Core's native: the manager's list is looked
    // for on a timer, InitializationCheckInterval seconds apart, until InitalizePoiManger has filled it.
    constexpr float InitializationCheckInterval = 0.25f;

    void CheckPoiManagerInitialization(FWeakObjectPtr Manager)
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

    AFortGameModeZone* GameModeOf(UWorld* World)
    {
        return World ? Cast<AFortGameModeZone>(reinterpret_cast<UObject*>(World->GetAuthGameMode())) : nullptr;
    }
}

void AFortPoiManager::HandleMatchHasStarted()
{
#if WITH_SERVER_CODE
    // InitalizePoiManger has run (HandleMatchHasStarted). It put a volume in SmallTickUpdatedPoi when ShouldTickUpdate
    // held: LargeGameVolume squared above the squared diagonal of the volume's actor bounds. The volumes Core shaped have
    // no registered component for those bounds, so their test is done again on their box.
    TArray<AFortPoiVolume*>& Volumes = AllPoiVolumes;
    TArray<AFortPoiVolume*>& SmallVolumes = SmallTickUpdatedPoi;
    // Season 11 only (UsesMapPoiData): 5.0 to 10.40's managers have LargePoiVolumes too, and keep Core's sort below.
    const bool bGrid = UsesMapPoiData() && HasPoiGrid();
    const TArray<AFortPoiVolume*> LargeVolumes = bGrid ? LargePoiVolumes : TArray<AFortPoiVolume*>();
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
            // own sort (by actor bounds, which Core's unregistered shapes may not give). A volume it didn't put on the
            // grid has to stay in the tick's list, whatever its size, or nothing visits it.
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
    Log::Info(L"POI: the match's POI manager has {} volumes, {} tested for Visit each tick{} ({} players a frame)", Volumes.Num(), SmallVolumes.Num(),
        bGrid ? std::format(L", {} on its grid", LargeVolumes.Num()) : std::wstring(), static_cast<int32_t>(MaxNumTestsPerFrame));
#endif
}

void AFortPoiManager::WatchInitialization(UWorld* World)
{
#if WITH_SERVER_CODE
    AFortPoiManager* Manager = World && FallbackBoxes().Num() > 0 ? Get(World) : nullptr;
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
        Log::Info(L"POI: {} lists the volumes when the match starts ({}'s OnHandleMatchHasStarted)", Manager->GetName().ToStdString(), GameMode->GetName().ToStdString());
        FMulticastScriptDelegate& MatchHasStarted = GameMode->OnHandleMatchHasStarted;
        MatchHasStarted.AddUniqueDynamic(Manager, HandleMatchHasStartedFunction->GetFName());
        return;
    }
    Log::Info(L"POI: {} lists the volumes when the match starts", Manager->GetName().ToStdString());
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
    const UProperty* Property = StaticClass() && AFortGameModeZone::HasOnHandleMatchHasStarted() && Finder::ResolveClassFunctionMap()
        ? AFortGameModeZone::StaticClass()->FindPropertyByName(FName(L"OnHandleMatchHasStarted")) : nullptr;
    const UFunction* Signature = Property && Property->GetClass()->HasAnyCastFlag(CASTCLASS_UMulticastDelegateProperty)
        ? static_cast<const UFunction*>(static_cast<const UMulticastDelegateProperty*>(Property)->SignatureFunction) : nullptr;
    HandleMatchHasStartedFunction = Signature ? StaticClass()->AddNativeFunction(L"HandleMatchHasStarted", &execHandleMatchHasStarted, Signature) : nullptr;
}
