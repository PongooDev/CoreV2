#pragma once

#include "Containers/Array.h"
#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "McpProfile.h"
#include "Finder.h"
#include "Online/FortMcpProfileWorld.h"
#include "ReflectionParams.h"
#include "UObject/AssetPtr.h"
#include "UObject/Class.h"
#include "UObject/UnrealType.h"

struct FMcpQueryResult;

// The player's creative profile (from 7.00; profileId=creative): their islands (the CreativePlot items) and its stats,
// last_used_plot among them. The server keeps one per player (AFortPlayerController::CreativeModeProfile).
class UFortMcpProfileCreative : public UMcpProfile
{
    DefineUnrealClass(UFortMcpProfileCreative, FortniteGame)
    DefineUFunction(SetLastUsedCreativePlot)
    DefineUFunction(SetCreativePlotMetadata)
    DefineUFunction(UpdatePlotPublishInfo)
    DefineUFunction(CreateNewIsland)

public:
    // Config (13.00 on; 15.30's DefaultEngine.ini: /Game/Playgrounds/Items/Plots/BRIsland_Mega, 775 x 775 cells): the plot
    // whose island is the Battle Royale map. Its playset has no level of its own. Read in place: Core's copy of a soft
    // pointer hasn't the build's layout, so DefineOptionalUProperty, which returns one, isn't for it.
    DefineUProperty(TAssetPtr<UObject>, DefaultBattleLabPlot)
    static bool HasDefaultBattleLabPlot() { return StaticClass() && Member_DefaultBattleLabPlot.IsAvailable(); }
    // Core's: whether Definition is that plot.
    static bool IsBattleLabPlot(const UObject* Definition)
    {
        UObject* const Default = HasDefaultBattleLabPlot() ? StaticClass()->GetDefaultObject(false) : nullptr;
        if (!Default || !Definition)
        {
            return false;
        }
        const TAssetPtr<UObject>& Plot = static_cast<UFortMcpProfileCreative*>(Default)->DefaultBattleLabPlot;
        const FStringAssetReference& Reference = Plot.ToStringReference();
        return Reference.IsValid() && Reference.GetLongPackageName().Equals(Definition->GetOutermost()->GetName(), ESearchCase::IgnoreCase);
    }

    // FBaseUrlContext's Callback, TDelegate<void(const FMcpQueryResult&)>: the command's answer.
    using FOnQueryComplete = TBaseDelegate<void, const FMcpQueryResult&>;

    // The MCP command that saves PlotItemId as the profile's last_used_plot (a NetRequest UFunction: ProcessEvent sends
    // it, as the game's own wrapper does, 7.10 0x1608550). Its FDedicatedServerUrlContext is the one the struct's
    // constructor makes (McpDedicatedServerCommandUrl, the server's credentials), as InitializeStruct leaves it: 7.10's
    // ServerLoadPlotForPortal_Implementation passes a fresh one. False on a build without the command.
    bool SetLastUsedCreativePlot(const FString& PlotItemId)
    {
        UFunction* Function = FindStaticFunction_SetLastUsedCreativePlot();
        Reflection::FParams Params(Function, true);
        return Function && Params.Set(L"PlotItemId", PlotItemId) && Params.Call(this);
    }

    // 7.40's (CL-5046157) command for an island's description (dedicated server). 7.40 has no wrapper for it (only its
    // FName's initialiser, 0x148BC6, is left), so it is sent the way the game's wrappers send the others
    // (ModifyCreativePlotPermissions, 0x174F650: the context copied into the parameters, then ProcessEvent), with
    // Callback in the context. From 4.2 the context is 0x38 bytes and its Callback (a heap FDelegateBase) is at +8 (7.40's
    // permissions request, 0x10C35F0, copies its delegate there). 8.20 (CL-5625478) grows the context to 0x80 bytes: there
    // Object's Completed gets the answer, bound as the server's other commands are (FDedicatedServerUrlContext::Bind with
    // the layout decoded from a McpDedicatedServerCommandUrl sender). False when the command isn't sent. DescriptionTags is a
    // parameter only on builds with island tags (in 14.50 to 15.30); the command replaces all of them.
    bool SetCreativePlotMetadata(const FString& PlotItemId, const FString& Locale, const FString& Title, const FString& Tagline, const TArray<FString>& DescriptionTags,
        const FString& YoutubeVideoId, const FString& Introduction, FOnQueryComplete& Callback, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
    {
        constexpr int32_t ContextSize = 0x38;
        constexpr int32_t CallbackOffset = 0x08;
        UFunction* Function = FindStaticFunction_SetCreativePlotMetadata();
        UProperty* ContextProperty = Function ? Function->FindPropertyByName(FName(L"Context", FNAME_Find)) : nullptr;
        if (!ContextProperty)
        {
            return false;
        }
        const bool bRelocatedCallback = ContextProperty->ElementSize == ContextSize && DelegateBase::UsesHeapAllocator();
        if (!bRelocatedCallback && !Finder::ResolveOutpostMcpRequestLive())
        {
            return false;
        }
        Reflection::FParams Params(Function, true);
        if (!Params.Set(L"PlotItemId", PlotItemId) || !Params.Set(L"Locale", Locale) || !Params.Set(L"Title", Title) || !Params.Set(L"Tagline", Tagline)
            || (Params.Has(L"DescriptionTags") && !Params.Set(L"DescriptionTags", DescriptionTags)) || !Params.Set(L"YoutubeVideoId", YoutubeVideoId) || !Params.Set(L"Introduction", Introduction))
        {
            return false;
        }
        uint8_t* Context = static_cast<uint8_t*>(Params.GetAddress(L"Context"));
        if (bRelocatedCallback)
        {
            Callback.RelocateTo(Context + CallbackOffset);
        }
        else
        {
            reinterpret_cast<FDedicatedServerUrlContext*>(Context)->Bind(Object, Completed);
        }
        return Params.Call(this);
    }

    // UpdatePlotPublishInfo {PlotItemId, LinkCode, LinkVersion} (dedicated server; 7.40's FName, 0x5A39E70): the island's
    // code and version after a publish (Core-Backend sets island_code, last_published_version and last_published_date,
    // which 10.10's item loader 0x1743F30 reads for the Island Select). No build's server code sending it is left (its
    // publish is stripped); sent as the server's other commands are. False on a build without it.
    bool UpdatePlotPublishInfo(const FString& PlotItemId, const FString& LinkCode, int32_t LinkVersion)
    {
        UFunction* Function = FindStaticFunction_UpdatePlotPublishInfo();
        Reflection::FParams Params(Function, true);
        if (!Function || !Params.Set(L"PlotItemId", PlotItemId) || !Params.Set(L"LinkCode", LinkCode) || !Params.Set(L"LinkVersion", LinkVersion))
        {
            return false;
        }
        FDedicatedServerUrlContext* Context = static_cast<FDedicatedServerUrlContext*>(Params.GetAddress(L"Context"));
        if (Context && Finder::ResolveOutpostMcpRequestLive())
        {
            Context->Bind(nullptr, nullptr);
        }
        return Params.Call(this);
    }

    // CreateNewIsland {TemplateId, Locale, Title} (dedicated server): a new island of that plot, named Title. Object's
    // Completed gets the answer. The game's wrapper (15.21 0x32D0BB0) went with its only caller in 16.20. False when the
    // command isn't sent: a build without it, or one whose command takes no Locale and Title (10.10 CL-7955722).
    bool CreateNewIsland(const FString& TemplateId, const FString& Locale, const FString& Title, UObject* Object, void (*Completed)(UObject* Object, const void* Result))
    {
        UFunction* Function = FindStaticFunction_CreateNewIsland();
        Reflection::FParams Params(Function, true);
        if (!Function || !Params.Set(L"TemplateId", TemplateId) || !Params.Set(L"Locale", Locale) || !Params.Set(L"Title", Title))
        {
            return false;
        }
        FDedicatedServerUrlContext* Context = static_cast<FDedicatedServerUrlContext*>(Params.GetAddress(L"Context"));
        if (!Context || !Finder::ResolveOutpostMcpRequestLive())
        {
            return false;
        }
        Context->Bind(Object, Completed);
        return Params.Call(this);
    }
};
