#include "pch.h"
#include "Athena/FortPlaylistAthena.h"
#include "FortPlaylistUserOptions.h"
#include "FortRuntimeOptions.h"
#include "Containers/ScriptArray.h"
#include "Misc/StringAssetReference.h"
#include "UObject/UnrealType.h"
#include "Log.h"

#include <cwchar>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogFort, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogFort)

FString UFortPlaylist::PlaylistNameText() const
{
    if (Member_PlaylistName.IsAvailable())
    {
        return static_cast<FName>(PlaylistName).ToString();
    }
    // 3.5 to 4.2 keep PlaylistName on UFortPlaylistAthena, an FName there too (4.1 +0x188).
    UClass* AthenaClass = UFortPlaylistAthena::StaticClass();
    if (AthenaClass && UFortPlaylistAthena::HasPlaylistName() && IsA(AthenaClass))
    {
        return static_cast<FName>(static_cast<const UFortPlaylistAthena*>(this)->PlaylistName).ToString();
    }
    return FString(L"none");
}

TArray<UFortSharedAssetList*> UFortPlaylist::GetConditionalAssetLists() const
{
    TArray<UFortSharedAssetList*> Lists;
    const UFortConditionalAssetGroup* Group = HasConditionalAssetGroup() ? static_cast<UFortConditionalAssetGroup*>(ConditionalAssetGroup) : nullptr;
    const UFortRuntimeOptions* Options = UFortRuntimeOptions::HasPlaylistConditionalFlags() ? UFortRuntimeOptions::Get() : nullptr;
    if (!Group || !Options || !UFortConditionalAssetGroup::HasConditionalAssetsToLoad())
    {
        return Lists;
    }
    // As 8.51's LoadCurrentPlaylistData (0xFE4E60) finds them: each flag's list, the key compared without its case.
    const TArray<FString>& Flags = Options->PlaylistConditionalFlags;
    const TMap<FString, UFortSharedAssetList*>& AssetsToLoad = Group->GetConditionalAssetsToLoad();
    for (const FString& Flag : Flags)
    {
        for (const TPair<FString, UFortSharedAssetList*>& Entry : AssetsToLoad)
        {
            if (Entry.Value && _wcsicmp(*Entry.Key, *Flag) == 0)
            {
                Lists.Add(Entry.Value);
                break;
            }
        }
    }
    return Lists;
}

static void AddLevelPackageNames(TArray<FString>& PackageNames, const TArray<TAssetPtr<UWorld>>& Levels)
{
    for (int32_t Index = 0; Index < Levels.Num(); ++Index)
    {
        const FStringAssetReference& Level = SoftElementAt(Levels, Index).ToStringReference();
        if (Level.IsValid())
        {
            PackageNames.Add(Level.GetLongPackageName());
        }
    }
}

void UFortPlaylist::TakeAdditionalLevelsOf(const UFortPlaylist* Other)
{
    if (!Other || Other == this || !HasAdditionalLevels())
    {
        return;
    }
    using FLevel = TAssetPtr<UWorld>;
    const TArray<FLevel>& Source = Other->AdditionalLevels;
    TArray<FLevel>& Levels = AdditionalLevels;
    for (int32_t Index = 0; Index < Levels.Num(); ++Index)
    {
        SoftElementAt(Levels, Index).SetPath(FString());
    }
    // The elements' stride is the build's (SoftElementAt), so the array is made anew untyped.
    FScriptArray& Storage = reinterpret_cast<FScriptArray&>(Levels);
    Storage.Empty();
    if (Source.Num() > 0)
    {
        Storage.AddZeroed(Source.Num(), static_cast<int32_t>(sizeof(FLevel) + (ObjectLayout::Current.bSoftObjectPaths ? Reflection::SoftPathGrowth<FLevel> : 0)));
    }
    for (int32_t Index = 0; Index < Levels.Num(); ++Index)
    {
        SoftElementAt(Levels, Index).SetPath(SoftElementAt(Source, Index).ToStringReference().ToString());
    }
}

TArray<FString> UFortPlaylist::GetAdditionalLevelPackageNames() const
{
    TArray<FString> PackageNames;
    const auto AddLevels = [&PackageNames](const TArray<TAssetPtr<UWorld>>& Levels) { AddLevelPackageNames(PackageNames, Levels); };
    if (HasAdditionalLevels())
    {
        AddLevels(AdditionalLevels);
    }
    for (UFortSharedAssetList* List : GetConditionalAssetLists())
    {
        AddLevels(List->SharedAdditionalLevels);
    }
    return PackageNames;
}

TArray<FString> UFortPlaylist::GetAdditionalLevelServerOnlyPackageNames() const
{
    TArray<FString> PackageNames;
    if (HasAdditionalLevelsServerOnly())
    {
        AddLevelPackageNames(PackageNames, AdditionalLevelsServerOnly);
    }
    return PackageNames;
}

bool UFortPlaylist::IsPlaylistNamed(FName Name) const
{
    if (Member_PlaylistName.IsAvailable())
    {
        return static_cast<FName>(PlaylistName) == Name;
    }
    UClass* AthenaClass = UFortPlaylistAthena::StaticClass();
    if (AthenaClass && UFortPlaylistAthena::HasPlaylistName() && IsA(AthenaClass))
    {
        return static_cast<FName>(static_cast<const UFortPlaylistAthena*>(this)->PlaylistName) == Name;
    }
    return false;
}

bool UFortPlaylist::IsShowdownPlaylist() const
{
    UClass* AthenaClass = UFortPlaylistAthena::StaticClass();
    if (AthenaClass && UFortPlaylistAthena::HasIsTournament() && IsA(AthenaClass) && static_cast<const UFortPlaylistAthena*>(this)->bIsTournament)
    {
        return true;
    }
    // CL-4480234 0x11A7750: the playlist name against the three, without case (towlower), each its EFortShowdownMatchType.
    // 6.20's (CL-4497486 0x11E9D90) compares three more after them, Fortnitemares' tournament playlists (CoreV2 #427: a
    // Playlist_Deimos_SoloShow match sent no eliminations, so its players saw no elimination points). The ShowdownAlt
    // playlists are the newer content's Arena tournaments, which a 6.30 server can be assigned: they carry the same scoring
    // HUD (CoreV2 #463: a ShowdownAlt_Solo match sent no eliminations, so its players saw no scoring alerts). No build of
    // these years has playlists of those names.
    if (!Member_PlaylistName.IsAvailable())
    {
        return false;
    }
    const FString Name = static_cast<FName>(PlaylistName).ToString();
    for (const wchar_t* Showdown : { L"Playlist_Showdown_Solo", L"Playlist_Showdown_Duos", L"Playlist_Showdown_Squads", L"Playlist_Deimos_SoloShow",
             L"Playlist_Deimos_DuoShow", L"Playlist_Deimos_SquadShow", L"Playlist_ShowdownAlt_Solo", L"Playlist_ShowdownAlt_Duos",
             L"Playlist_ShowdownAlt_Squads" })
    {
        if (Name.Equals(Showdown, ESearchCase::IgnoreCase))
        {
            return true;
        }
    }
    return false;
}

int32_t FPlaylistPropertyArray::SetPropertyOverrides(const UFortPlaylistAthena* Playlist, const TMap<FString, FString>* MatchOptions)
{
    int32_t Set = 0;
#if WITH_SERVER_CODE
    if (!Member_PropertyOverrides.IsAvailable() || !FPropertyOverride::IsAvailable())
    {
        return 0;
    }
    // The overrides are the match's: a playlist that takes another's place starts with none of the last one's.
    TStructArray<FPropertyOverride>& Overrides = PropertyOverrides;
    const bool bHadOverrides = Overrides.Num() > 0;
    Overrides.Empty();

    UPlaylistUserOptions* UserOptions = Playlist && MatchOptions && MatchOptions->Num() > 0 && UFortPlaylist::HasUserOptions() ? static_cast<UPlaylistUserOptions*>(Playlist->UserOptions) : nullptr;
    const TArray<UPlaylistUserOptionBase*>* Options = UserOptions ? &static_cast<TArray<UPlaylistUserOptionBase*>&>(UserOptions->Options) : nullptr;
    const FString PlaylistText = Playlist ? Playlist->PlaylistNameText() : FString(L"none");
    for (int32_t Index = 0; Options && Index < Options->Num(); ++Index)
    {
        // The key the lobby sent the option's value under, and so the one AFortGameMode::OnGivenMatchAssignment gave the
        // game state's MatchOptions (CL-4424678 0xE4C2A0). The game compares its strings without their case.
        UPlaylistUserOptionBase* Option = (*Options)[Index];
        const FString ScopedKey = Option ? Option->GetOptionKey(true) : FString();
        const FString* Value = nullptr;
        for (const TPair<FString, FString>& MatchOption : *MatchOptions)
        {
            if (!ScopedKey.IsEmpty() && _wcsicmp(*MatchOption.Key, *ScopedKey) == 0)
            {
                Value = &MatchOption.Value;
                break;
            }
        }
        if (!Value || Value->IsEmpty())
        {
            continue;
        }
        // "<scope>:<OptionKey>" (0xEF0A60). An option without a scope is one of the playlist's own properties, which the
        // build changes on a copy of the playlist (OverridePlaylist); 6.01's only options are its Creative mutators'.
        const FString PropertyName = Option->GetOptionKey(false);
        const int32_t ScopeLength = ScopedKey.Len() - PropertyName.Len() - 1;
        const wchar_t* const ScopedText = *ScopedKey;
        if (PropertyName.IsEmpty() || ScopeLength <= 0 || ScopedText[ScopeLength] != L':' || _wcsicmp(ScopedText + ScopeLength + 1, *PropertyName) != 0)
        {
            UE_LOG(LogFort, Warning, TEXT("PLAYLIST: Unknown property override %s (%s's %s has no scope: a property of the playlist itself, which Core doesn't override)"), *ScopedKey, *PlaylistText,
                *Option->GetName());
            continue;
        }

        FPropertyOverride& Override = Overrides.AddDefaulted();
        Override.PropertyScope = ScopedKey.Left(ScopeLength);
        Override.PropertyName = PropertyName;
        Override.PropertyData = *Value;
        MarkItemDirty(Override);
        ++Set;
        UE_LOG(LogFort, Log, TEXT("PLAYLIST: Applied property override %s - %s"), *ScopedKey, **Value);
    }
    // Emptied and not filled again: the clients' copies of the old items go with the array's next replication.
    if (bHadOverrides && Set == 0)
    {
        MarkArrayDirty();
    }
    if (Set > 0)
    {
        UE_LOG(LogFort, Log, TEXT("PLAYLIST: %s takes %d of its %d user options from the match's options"), *PlaylistText, Set, Options->Num());
    }
#endif
    return Set;
}
