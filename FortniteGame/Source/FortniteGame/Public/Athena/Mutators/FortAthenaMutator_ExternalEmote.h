#pragma once

#include "Athena/Mutators/FortAthenaMutator.h"
#include "Player/FortControllerComponent_ExternalEmote.h"
#include "Reflection.h"

class APlayerController;

// A playlist's event emotes (12.41: Playlist_Music_High's MusicGameplayModifier spawns MusicEmoteMutator_C, GlobalEmotes
// EID_Cyclone, EID_CycloneHeadBang and EID_Intensity). Each player controller gets a
// UFortControllerComponent_ExternalEmote with GlobalEmotes.
class AFortAthenaMutator_ExternalEmote : public AFortAthenaMutator
{
    DefineUnrealClass(AFortAthenaMutator_ExternalEmote, FortniteGame)

public:
    DefineUStructArrayProperty(FExternalEmoteCategory, GlobalEmotes)

    // 21.40's AFortAthenaMutator::HandleInitNewPlayer override. Stripped in 12.41: slot 0xD7 (0x6B8) is j_nullsub_4
    // (0x7FF7BDE8F8A0), where PerkSystemMutator's override makes its component, and nothing else in the server makes the
    // emote component. The game mode's own call (InitNewPlayer's mutator loop) isn't in the client build either, so
    // Core's AFortGameModeZone::Login calls it, as it does PerkSystemMutator's.
    void HandleInitNewPlayer(APlayerController* NewPlayer);
    static void HandleInitNewPlayerForAll(APlayerController* NewPlayer);
};
