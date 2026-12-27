#pragma once

#include "Containers/UnrealString.h"
#include "GameplayEffect.h"
#include "Items/FortItemDefinition.h"
#include "ReflectionParams.h"
#include "StructArray.h"
#include "UObject/Object.h"
#include "UObject/PrimaryAssetId.h"

// 11.00 (CL-9603448, Chapter 2's medals): what an accolade is (EFortAccoladeType). Medals fill the daily punch card.
class EFortAccoladeType
{
    DefineUnrealEnum(EFortAccoladeType, FortniteGame)
    DefineUEnumValue(Medal)
};

// An accolade (Athena/Items/Accolades): its XP (XpRewardAmount on AthenaAccoladeXP), its popup's place and its type.
// 12.20+: XP an accolade also gives to another track (Type Accolade.Metadata.SecondaryXp.Faction: the Spy Games faction
// whose UFortPlayerPerksItemDefinition::SecondaryXpSource is that tag).
struct FAccoladeSecondaryXpType
{
    DefineUnrealStruct(FAccoladeSecondaryXpType, FortniteGame)
    DefineUProperty(FGameplayTag, Type)
    DefineUStructProperty(FScalableFloat, XpAmount)
};

class UFortAccoladeItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortAccoladeItemDefinition, FortniteGame)
    DefineUFunction(GetAccoladeXpValue)
    // GetAccoladeXpValue times XpRewardScalarByCount at Count (1 when the accolade sets none).
    DefineUFunction(GetAccoladeXpValueWithCountScalar)
    // 15.00 on.
    DefineUFunction(GetAccoladeSubtype)
    DefineUFunction(GetAccoladeType)
    DefineUFunction(GetPriority)
    // 11.00: an accolade the account earns once a day (AccoladeId_FirstMatchOfDay).
    DefineUProperty(bool, bOnlyAllowOncePerDay)
    // GetAccoladeXpValue's source: Value times the row of AthenaAccoladeXP it names.
    DefineUStructProperty(FScalableFloat, XpRewardAmount)
    DefineUStructArrayProperty(FAccoladeSecondaryXpType, SecondaryXpValues)

public:
    static bool HasOnlyAllowOncePerDay() { return Member_bOnlyAllowOncePerDay.IsAvailable(); }
    static bool HasXpRewardAmount() { return Member_XpRewardAmount.IsAvailable(); }
    static bool HasSecondaryXpValues() { return FAccoladeSecondaryXpType::StaticStruct() && Member_SecondaryXpValues.IsAvailable(); }
    static bool HasAccoladeSubtype() { return FindStaticFunction_GetAccoladeSubtype() != nullptr; }
    int32_t GetAccoladeXpValue() const { return CallGetter<int32_t>(FindStaticFunction_GetAccoladeXpValue()); }
    int32_t GetAccoladeXpValueWithCountScalar(int32_t Count) const
    {
        UFunction* const Function = FindStaticFunction_GetAccoladeXpValueWithCountScalar();
        if (!Function)
        {
            return GetAccoladeXpValue();
        }
        Reflection::FParams Params(Function);
        Params.Set(L"Count", Count);
        return Params.Call(const_cast<UFortAccoladeItemDefinition*>(this)) ? Params.Take<int32_t>(L"ReturnValue") : 0;
    }
    uint8_t GetAccoladeType() const { return CallGetter<uint8_t>(FindStaticFunction_GetAccoladeType()); }
    uint8_t GetPriority() const { return CallGetter<uint8_t>(FindStaticFunction_GetPriority()); }

private:
    template <typename T>
    T CallGetter(UFunction* Function) const
    {
        Reflection::FParams Params(Function);
        return Function && Params.Call(const_cast<UFortAccoladeItemDefinition*>(this)) ? Params.Take<T>(L"ReturnValue") : T();
    }
};

// One accolade the player earned in the match and how many times (PlayerAccolades); TemplateId is the game's.
struct FAthenaAccolades
{
    DefineUnrealStruct(FAthenaAccolades, FortniteGame)
    DefineUProperty(UFortAccoladeItemDefinition*, AccoladeDef)
    DefineUProperty(FString, TemplateId)
    DefineUProperty(int32_t, Count)
};

// An XP event as the quest manager's OnObjectiveStatXPGranted gives it to the XP component's OnXPEvent.
struct FXPEventInfo
{
    DefineUnrealStruct(FXPEventInfo, FortniteGame)
    DefineUProperty(FName, EventName)
    DefineUProperty(uint8_t, Priority)
    DefineUProperty(int32_t, EventXpValue)
    DefineUProperty(int32_t, TotalXpEarnedInMatch)
    DefineUProperty(FPrimaryAssetId, Accolade)
    // The part of EventXpValue the player's Supercharged XP gave. OnXPEvent doesn't copy it: the client's feed shows an
    // event as rested (HUD_XP_Feed_Entry's OpenWidget bIsRested) while the replicated RestXP is above 0.
    DefineOptionalUProperty(int32_t, RestedValuePortion)
    // What is left of the player's Supercharged XP after the event: OnXPEvent stores it in RestXP.
    DefineOptionalUProperty(int32_t, RestedXPRemaining)

public:
    static bool HasRestedXPRemaining() { return Member_RestedXPRemaining.IsAvailable(); }
    static bool HasRestedValuePortion() { return Member_RestedValuePortion.IsAvailable(); }
};

class UFortQuestManager;
struct FFortQuestObjectiveCompletion;

// 11.00: the player controller's XP in the match (AFortPlayerControllerAthena::XPComponent). Its OnXPEvent (intact, bound
// to the quest manager's OnObjectiveStatXPGranted) replicates the event's popup (EventArray) and, for an accolade the
// asset manager has loaded, keeps it in PlayerAccolades (a higher tier takes its AccoladeToReplace's place); OnXpUpdated
// (bound to OnXpValueDeltasUpdate) adds the XP to the replicated totals.
class UFortPlayerControllerAthenaXPComponent : public UObject
{
    DefineUnrealClass(UFortPlayerControllerAthenaXPComponent, FortniteGame)
    DefineUFunction(OnXPEvent)
    DefineUFunction(OnXpUpdated)
    DefineUFunction(InitRestedXp)
    DefineUFunction(OnMatchResultsReported)
    // Bound to the controller's OnQuestObjectiveStateChanged (FortQuestManager.cpp, RegisterWithQuestManager).
    DefineUFunction(QuestObjectiveUpdated)
    // Intact (12.00 0x...418A90): the player state's SeasonLevelUIDisplay from the controller's AthenaProfile level stat.
    DefineUFunction(OnProfileUpdated)
    // 11.00+ NetClient RPCs with no sender in any build on hand (see SendEndOfMatchMedals).
    DefineUFunction(ClientMedalsRecived)
    DefineUFunction(ClientQuestsUpdated)

public:
    DefineUStructArrayProperty(FAthenaAccolades, PlayerAccolades)
    DefineUProperty(int32_t, TotalXpEarned)
    // Replicated (OnRep_bRegisteredWithQuestManager); the client's in-match XP bar waits for it.
    DefineOptionalUProperty(bool, bRegisteredWithQuestManager)
    // Replicated: the player's Supercharged XP (the athena profile's rested_xp) the client's XP bar shows.
    DefineOptionalUProperty(int32_t, RestXP)

    static bool IsAvailable() { return StaticClass() && Member_PlayerAccolades.IsAvailable() && Member_TotalXpEarned.IsAvailable(); }
    static bool HasRestXP() { return Member_RestXP.IsAvailable(); }

    // Server: binds OnXPEvent and OnXpUpdated to the quest manager's XP delegates, QuestObjectiveUpdated to the
    // controller's OnQuestObjectiveStateChanged, and sets bRegisteredWithQuestManager (FortQuestManager.cpp, where the
    // delegates are).
    void RegisterWithQuestManager(UFortQuestManager* QuestManager);
    // Server: the athena profile's stats changed (UMcpProfile::GetItemsUpdatedDelegate); runs OnProfileUpdated.
    void HandleAthenaProfileUpdated(int64_t UpdateArgument);
    // Server: the Supercharged XP the match's XP events took (EndBattleRoyaleGame's RestedXPAccum); TotalXpEarned
    // includes it.
    int32_t GetRestedXPAccum() const;
    // Server: whether the events could take any: the bound profile's season has a RestedXpMultiplier above 1.
    bool HasRestedXPMultiplier() const;

    // Server: the medals the client hasn't been sent yet, for the end-of-match screen's punch card.
    void SendEndOfMatchMedals();
    // Server, as the player's match results are answered: what is left of the match's medals and quest progress.
    void SendEndOfMatchMedalsAndQuests(UFortQuestManager* QuestManager);
    // Server, as the player's match ends (out of it, gone, or its report answered): ClientQuestsUpdated, once a match,
    // then the progress held in the match is saved (FortQuestManager.cpp, #1128).
    void SendEndOfMatchQuests(UFortQuestManager* QuestManager);
    // Server: a Reboot Van brought the player back, so the match SendEndOfMatchQuests ended for them goes on.
    void ResumeMatchAfterReboot(UFortQuestManager* QuestManager);
    // The build's client shows the match's quest progress at its end, so a player's progress waits for it.
    static bool HoldsMatchQuestProgress();
    void ClientMedalsRecived(const TStructArray<FAthenaAccolades>& Medals);
    void ClientQuestsUpdated(const TStructArray<FFortQuestObjectiveCompletion>& PendingQuestChanges);

    // Server: MCP answered the player's EndBattleRoyaleGame (Core: the backend's answer to battleroyale/recordresults),
    // with the athena profile's revision after it. The intact native (11.00 CL-9562734 RVA 0x13987C0) stores it in the
    // replicated HasBRMatchReportCompletedProfileVer; its caller, the server's MCP completion, is compiled out. The
    // end-of-match XP screen shows Ready Up only once it isn't 0 (UAthenaMatchXPScreenWidget::IsMatchMakingButtonEnabled
    // RVA 0x3AFC470, with UFortRuntimeOptions::AllowInGameMatchmaking); Ready Up syncs the client's athena profile to it
    // before it matchmakes (RVA 0x13890D0).
    void OnMatchResultsReported(int64_t ProfileRevision)
    {
        Reflection::FParams Params(FindStaticFunction_OnMatchResultsReported(), true);
        if (Params.Set(L"ProfileRevision", ProfileRevision))
        {
            Params.Call(this);
        }
    }
};
