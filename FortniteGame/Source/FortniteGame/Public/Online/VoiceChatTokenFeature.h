#pragma once

#include "Containers/UnrealString.h"
#include "Delegates/Delegate.h"
#include "Features/IModularFeature.h"
#include "Misc/Optional.h"
#include "Natives.h"
#include "UObject/NameTypes.h"

// What a server's AFortGameModeZone (and its subclasses) asks for its players' Vivox access tokens: the modular
// feature "VoiceChatToken", which a server-only plugin registers (none of the client builds Core's servers run has one,
// so without Core the game mode finds no implementation and sends no voice login at all). Name and functions from the
// 21.40 PDB (IVoiceChatTokenFeature : IModularFeature, GenerateClientLoginToken and GenerateClientJoinToken, there
// asynchronous, with a delegate for the answer); 1.7.2 to 7.10 call the two synchronously and send the token right
// after (7.00):
// - AFortGameModeZone's voice login (slot +0xBE8, 0xEE0690; AFortGameModeAthena's 0xC23370 for a team of more than
//   one): GenerateClientLoginToken(PlayerController's voice name ".<accountId>.", Token), then
//   ClientVoiceChatLogin(name, Token) (0x1627BA0).
// - Its channel join (+0xBF0, 0xEE0480; Athena's 0xC23250, same team test): the channel from the game mode's
//   GenerateVoiceChatChannel (+0xC00), GenerateClientJoinToken(name, channel, Token), then
//   ClientVoiceChatChannelJoin(name, channel, Token) (0x1627A10). Athena's +0xC08 (0xC23490, after a team change) asks
//   for the 3D channel's join the same way, unless bDisable3DVoiceChat.
// The game reads both slots straight off the feature's vtable (slot 0, slot 1) and frees Token's buffer itself.
class IVoiceChatTokenFeature : public IModularFeature
{
public:
    // The name the game looks the feature up by (FName("VoiceChatToken"), 7.00 0xEE0890).
    static FName GetModularFeatureName()
    {
        static const FName FeatureName(L"VoiceChatToken");
        return FeatureName;
    }

    // A login token for PlayerName, the player's Vivox account name.
    virtual void GenerateClientLoginToken(const FString& PlayerName, FString& OutToken) = 0;
    // A token for PlayerName to join ChannelName.
    virtual void GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, FString& OutToken) = 0;
};

// UE 4.23's VoiceChat plugin types (VoiceChat.h), as 8.20 to 8.40's FVivoxVoiceChat reads them: [VoiceChat.Vivox]
// MinDistance and MaxDistance are ints there (GetInt, 8.30 0xBCDCE0), Rolloff a float.
enum class EVoiceChatChannelType : uint8_t
{
    NonPositional,
    Positional,
    Echo
};

enum class EVoiceChatAttenuationModel : uint8_t
{
    None,
    InverseByDistance,
    LinearByDistance,
    ExponentialByDistance
};

struct FVoiceChatChannel3dProperties
{
    EVoiceChatAttenuationModel AttenuationModel = EVoiceChatAttenuationModel::InverseByDistance;
    int32_t MinDistance = 100;
    int32_t MaxDistance = 3000;
    float Rolloff = 1.0f;
};

// 21.40's TDelegate<void(const FString&, const FString&)> of the asynchronous token calls: the token, then the error
// (empty on success). The typedef's name is Core's; the PDB has only the delegate's type.
using FOnVoiceChatTokenComplete = TBaseDelegate<void, const FString&, const FString&>;

// The same feature as 8.20 to 8.40 (UE 4.23, the VoiceChat/VivoxVoiceChat plugins) lay it out: the client asks the
// backend for its own login token (POST .../voice/{accountId}/createLoginToken), so the server only signs join tokens.
// AFortGameModeZone's answer to ServerVoiceChatRequestJoinToken (8.30 0x12354D0, 8.20 0x117BE00, the same 0x422-byte
// body on 8.40) calls slot 1 as GenerateClientJoinToken(account id, channel, NonPositional, unset 3D properties) and
// sends the FString it returns with ClientVoiceChatSendJoinToken. 21.40 keeps the slot order with delegates added, and a
// third slot that 12.x's server calls instead (below).
// From 10.00 (CL-7704164 0x1586B30; 10.40 0x15B8B20, 11.01 0x16EAB90, 11.10 the call at 0x170FD3F) the feature's name is
// "VivoxVoiceChatToken"; the call is the same, for "s-" + the channel (as 9.21 to 9.41 already ask).
class IVoiceChatTokenFeatureWithChannelType : public IModularFeature
{
public:
    static FName GetModularFeatureName()
    {
        static const FName FeatureName(L"VivoxVoiceChatToken");
        return Natives::bVivoxVoiceChatTokenFeature ? FeatureName : IVoiceChatTokenFeature::GetModularFeatureName();
    }

    virtual FString GenerateClientLoginToken(const FString& PlayerName) = 0;

    // 12.x's join (slot 2; 21.40 keeps it there, after the 3D overload): asynchronous, the answer through
    // OnComplete(Token, Error). The join's answer (12.30 0x1DC1DE0, image-base relative; 12.10 the call
    // returning to 0x1D31B35) calls it as (account id, "s-" + channel, NonPositional, OnComplete), and OnComplete's
    // instance sends ClientVoiceChatSendJoinToken(Token not empty, Error, Token) (12.30 0x1DAF7B0). The caller hands
    // OnComplete over by value and doesn't destroy it after the call (MSVC's callee-destroyed by-value argument). Earlier
    // builds never call this slot, so adding it changes nothing there; on 12.10 the game read Core's two-slot vtable's
    // slot 2 and called the next vtable's RTTI locator. 12.x's slots 0 and 1 take delegates too, but its server calls only
    // this one (the only lookup of the feature), so they keep 8.20 to 11.x's synchronous form.
    // Declared before the 3D overload: MSVC lays a group of overloaded virtuals out in reverse order of declaration.
    virtual void GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, EVoiceChatChannelType ChannelType, FOnVoiceChatTokenComplete OnComplete) = 0;
    virtual FString GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, EVoiceChatChannelType ChannelType, const TOptional<FVoiceChatChannel3dProperties>& Channel3dProperties) = 0;
};

// 13.00 on, as 21.40's IVoiceChatTokenFeature has it: slot 2's join also takes the client's address. The join's answer
// (13.00 0x22FB360; 21.40 FFortGameModeVoiceChatHelper::SendVoiceChatToken 0x149E3F910) calls it as (account id,
// ClientIP = PC->GetNetConnection()->LowLevelGetRemoteAddress(false), "s-" + channel, NonPositional, OnComplete), the
// delegate handed over by value as on 12.x. The class name is Core's (Core's IVoiceChatTokenFeature is 1.7.2 to 7.10's
// form). Only slot 2 is called (the feature's only lookup), so slots 0 and 1 keep 12.x's forms.
// Finder::ResolveModularFeaturesLive tells the two calls apart (Natives::bVoiceChatTokenJoinTakesClientIP).
class IVoiceChatTokenFeatureWithClientIP : public IModularFeature
{
public:
    static FName GetModularFeatureName()
    {
        return IVoiceChatTokenFeatureWithChannelType::GetModularFeatureName();
    }

    virtual FString GenerateClientLoginToken(const FString& PlayerName) = 0;
    // Declared before the 3D overload, so MSVC puts it at slot 2 (see above).
    virtual void GenerateClientJoinToken(const FString& PlayerName, const FString& ClientIP, const FString& ChannelName, EVoiceChatChannelType ChannelType, FOnVoiceChatTokenComplete OnComplete) = 0;
    virtual FString GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, EVoiceChatChannelType ChannelType, const TOptional<FVoiceChatChannel3dProperties>& Channel3dProperties) = 0;
};
