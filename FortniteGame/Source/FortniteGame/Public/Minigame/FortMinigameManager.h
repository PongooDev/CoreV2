#pragma once

#include "Reflection.h"
#include "UObject/Object.h"

struct FGameplayTagContainer;

// A player's stat sender to their island game (from 6.20; UFortRegisteredPlayerInfo::MinigameManagers by sub game, which
// AFortPlayerController::GetMinigameManager reads). SendStatEventWithTags (10.40 0x176D8D0, intact) hands the event to
// CurrentMinigame's NotifyStatEvent on the server, which counts it for each TrackedStats filter that matches: the game's own
// senders go through it (AFortGameMode::Killed's kills and assists, the vehicle tricks, the island devices' Blueprints).
class UFortMinigameManager : public UObject
{
    DefineUnrealClass(UFortMinigameManager, FortniteGame)

public:
    DefineUFunction(SendStatEventWithTags)
    DefineUFunction(GetSourceAndContextTags)
    static bool HasStatEvents() { return FindStaticFunction_SendStatEventWithTags() && FindStaticFunction_GetSourceAndContextTags(); }

    void SendStatEventWithTags(uint8_t Type, UObject* TargetObject, const FGameplayTagContainer& TargetTags, const FGameplayTagContainer& SourceTags,
        const FGameplayTagContainer& ContextTags, int32_t Count);
    void GetSourceAndContextTags(FGameplayTagContainer& OutSourceTags, FGameplayTagContainer& OutContextTags) const;
};
