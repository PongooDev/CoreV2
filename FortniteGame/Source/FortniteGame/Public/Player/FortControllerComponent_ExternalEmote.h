#pragma once

#include "Player/FortControllerComponent_Aircraft.h"
#include "Reflection.h"
#include "StructArray.h"

// One page of the emote wheel an external emote source adds (12.41 0x48): CategoryName, CategoryTitle,
// CategoryTitleMultipage and Emotes (FEmoteActionBinding: the emote and its keys).
struct FExternalEmoteCategory
{
    DefineUnrealStruct(FExternalEmoteCategory, FortniteGame)
};

// The player controller's emotes from outside its locker (12.41's Astronomical, MusicEmoteMutator_C). The client's emote
// wheel shows ExternalEmotes (replicated, OnRep_ExternalEmotes) as extra pages.
class UFortControllerComponent_ExternalEmote : public UFortControllerComponent
{
    DefineUnrealClass(UFortControllerComponent_ExternalEmote, FortniteGame)

public:
    DefineUStructArrayProperty(FExternalEmoteCategory, ExternalEmotes)
};
