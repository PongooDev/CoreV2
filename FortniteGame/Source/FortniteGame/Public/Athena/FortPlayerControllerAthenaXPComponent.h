#pragma once

#include "Containers/UnrealString.h"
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
class UFortAccoladeItemDefinition : public UFortItemDefinition
{
    DefineUnrealClass(UFortAccoladeItemDefinition, FortniteGame)
    DefineUFunction(GetAccoladeXpValue)
    DefineUFunction(GetAccoladeType)
    DefineUFunction(GetPriority)

public:
    int32_t GetAccoladeXpValue() const { return CallGetter<int32_t>(FindStaticFunction_GetAccoladeXpValue()); }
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
};

// 11.00: the player controller's XP in the match (AFortPlayerControllerAthena::XPComponent). Its OnXPEvent (intact)
// replicates the event's popup (EventArray) and, for an accolade the asset manager has loaded, keeps it in
// PlayerAccolades (a higher tier takes its AccoladeToReplace's place); OnXpUpdated adds the XP to the replicated totals.
class UFortPlayerControllerAthenaXPComponent : public UObject
{
    DefineUnrealClass(UFortPlayerControllerAthenaXPComponent, FortniteGame)
    DefineUFunction(OnXPEvent)
    DefineUFunction(OnXpUpdated)

public:
    DefineUStructArrayProperty(FAthenaAccolades, PlayerAccolades)
    DefineUProperty(int32_t, TotalXpEarned)

    static bool IsAvailable() { return StaticClass() && Member_PlayerAccolades.IsAvailable() && Member_TotalXpEarned.IsAvailable(); }

    void OnXPEvent(FName EventName, uint8_t Priority, int32_t EventXpValue, int32_t TotalXpEarnedInMatch, const FPrimaryAssetId& Accolade)
    {
        UFunction* Function = FindStaticFunction_OnXPEvent();
        if (!Function)
        {
            return;
        }
        Reflection::FParams Params(Function, true);
        FXPEventInfo* Event = static_cast<FXPEventInfo*>(Params.GetAddress(L"XPEvent"));
        if (!Event)
        {
            return;
        }
        Event->EventName = EventName;
        Event->Priority = Priority;
        Event->EventXpValue = EventXpValue;
        Event->TotalXpEarnedInMatch = TotalXpEarnedInMatch;
        Event->Accolade = Accolade;
        Params.Call(this);
    }

    void OnXpUpdated(int32_t CombatXp, int32_t SurvivalXp, int32_t BonusMedalXp, int32_t ChallengeXp, int32_t MatchXp, int32_t TotalXp)
    {
        UFunction* Function = FindStaticFunction_OnXpUpdated();
        if (!Function)
        {
            return;
        }
        Reflection::FParams Params(Function);
        Params.Set(L"InCombatXp", CombatXp);
        Params.Set(L"InServivalXp", SurvivalXp);
        Params.Set(L"InBonusMedalXp", BonusMedalXp);
        Params.Set(L"InChallengeXp", ChallengeXp);
        Params.Set(L"InMatchXp", MatchXp);
        Params.Set(L"InTotalXp", TotalXp);
        Params.Call(this);
    }
};
