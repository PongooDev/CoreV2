#include "pch.h"
#include "VivoxVoiceChatToken.h"
#include "BackendRequest.h"
#include "Containers/StringConv.h"
#include "Engine/World.h"
#include "Features/IModularFeatures.h"
#include "Finder.h"
#include "GameThread.h"
#include "Log.h"
#include "Math/UnrealMathUtility.h"
#include "Misc/Base64.h"
#include "Misc/CString.h"
#include "Misc/DateTime.h"
#include "Online/NotForLicensees/FortMcpConfig.h"
#include "TimerManager.h"

#include <bcrypt.h>

#include <type_traits>
#include "Logging/LogMacros.h"

DEFINE_LOG_CATEGORY_STATIC(LogOnlineVoice, Log, All);
CORE_LOG_WITHOUT_EVENT_TAG(LogOnlineVoice)

#pragma comment(lib, "bcrypt.lib")

// Base64url (RFC 4648 section 5) without padding, as Vivox's tokens have it.
static FString Base64Url(const uint8_t* Bytes, int32_t Size)
{
    const FString Standard = FBase64::Encode(Bytes, static_cast<uint32_t>(Size));
    FString Result;
    for (int32_t Index = 0; Index < Standard.Len(); ++Index)
    {
        const wchar_t Character = Standard[Index];
        if (Character != L'=')
        {
            Result.AppendChar(Character == L'+' ? L'-' : Character == L'/' ? L'_' : Character);
        }
    }
    return Result;
}

// Base64url of Text's UTF-8.
static FString Base64Url(const FString& Text)
{
    const FTCHARToUTF8 Utf8(*Text, Text.Len());
    return Base64Url(reinterpret_cast<const uint8_t*>(Utf8.Get()), Utf8.Length());
}

// A JSON string literal of Text: '"' and '\' escaped, control characters as \u00XX, the rest as it is (UTF-8 once
// the payload is encoded).
static FString JsonString(const FString& Text)
{
    FString Result = TEXT("\"");
    for (int32_t Index = 0; Index < Text.Len(); ++Index)
    {
        const wchar_t Char = Text[Index];
        if (Char == L'"' || Char == L'\\')
        {
            Result.AppendChar(L'\\');
            Result.AppendChar(Char);
        }
        else if (Char < 0x20)
        {
            Result += FString::Printf(TEXT("\\u%04x"), static_cast<uint32_t>(Char));
        }
        else
        {
            Result.AppendChar(Char);
        }
    }
    Result.AppendChar(L'"');
    return Result;
}

// HMAC-SHA256 of Text's UTF-8 with Key's UTF-8 bytes, through Windows' CNG.
static bool HmacSha256(const FString& Key, const FString& Text, uint8_t (&OutDigest)[32])
{
    const FTCHARToUTF8 KeyBytes(*Key, Key.Len());
    const FTCHARToUTF8 TextBytes(*Text, Text.Len());
    BCRYPT_ALG_HANDLE Algorithm = nullptr;
    if (!BCRYPT_SUCCESS(BCryptOpenAlgorithmProvider(&Algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, BCRYPT_ALG_HANDLE_HMAC_FLAG)))
    {
        return false;
    }
    BCRYPT_HASH_HANDLE Hash = nullptr;
    const bool bHashed = BCRYPT_SUCCESS(BCryptCreateHash(Algorithm, &Hash, nullptr, 0, reinterpret_cast<PUCHAR>(const_cast<char*>(KeyBytes.Get())), static_cast<ULONG>(KeyBytes.Length()), 0))
        && BCRYPT_SUCCESS(BCryptHashData(Hash, reinterpret_cast<PUCHAR>(const_cast<char*>(TextBytes.Get())), static_cast<ULONG>(TextBytes.Length()), 0))
        && BCRYPT_SUCCESS(BCryptFinishHash(Hash, OutDigest, sizeof(OutDigest), 0));
    if (Hash)
    {
        BCryptDestroyHash(Hash);
    }
    BCryptCloseAlgorithmProvider(Algorithm, 0);
    return bHashed;
}

// The feature the engine holds. Epic's module would own it and unregister it in ShutdownModule; Core's server ends
// with its process, so it stays registered (and allocated) until then.
static IModularFeature* RegisteredFeature = nullptr;

// FeatureType is FVivoxVoiceChatToken (5.10 to 8.00's FVivox), FVivoxVoiceChatChannelToken (8.20 to 12.61, UE 4.23's
// VivoxVoiceChat's interface) or FVivoxVoiceChatClientIPToken (13.00 on), whichever interface the build's game mode calls.
template <typename FeatureType>
static void RegisterFeature(const FString& Issuer, const FString& Domain, const FString& Key, int32_t TokenLifetimeSeconds)
{
    if (RegisteredFeature)
    {
        return;
    }
    FeatureType* Feature = new FeatureType(Issuer, Domain, Key, TokenLifetimeSeconds);
    // The game takes the IModularFeature* the registry gives back 8 bytes down to the interface (7.00 0xEE0731, "lea
    // rsi, [rax-8]"; 8.30's 0x12354D0 the same): the interface's vtable pointer, then its empty IModularFeature base.
    const ptrdiff_t BaseOffset = reinterpret_cast<uintptr_t>(static_cast<IModularFeature*>(Feature)) - reinterpret_cast<uintptr_t>(Feature);
    if (BaseOffset != 8)
    {
        UE_LOG(LogOnlineVoice, Error, TEXT("VoiceChatToken: Core's feature has its IModularFeature at +%lld, not +8 as the game reads it, so it isn't registered"), BaseOffset);
        delete Feature;
        return;
    }
    RegisteredFeature = Feature;

    const FName FeatureName = FeatureType::GetModularFeatureName();
    IModularFeatures& ModularFeatures = IModularFeatures::Get();
    ModularFeatures.RegisterModularFeature(FeatureName, Feature);

    // The lookup the game mode makes before each token (IsModularFeatureAvailable, then GetModularFeature) must give
    // this feature back.
    const int32_t Count = ModularFeatures.GetModularFeatureImplementationCount(FeatureName);
    const FeatureType* Found = Count > 0 ? &ModularFeatures.GetModularFeature<FeatureType>(FeatureName) : nullptr;
    if (Found != Feature)
    {
        UE_LOG(LogOnlineVoice, Error, TEXT("VoiceChatToken: registered, but the engine lists %d implementation(s) and its first isn't Core's, so the game mode won't use it"), Count);
        return;
    }
    UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: registered Core's Vivox token feature for %s (issuer %s, domain %s, tokens live %d s); the engine lists %d implementation(s), Core's first"),
        (std::is_same_v<FeatureType, FVivoxVoiceChatClientIPToken> ? TEXT("13.00's join with the client's address") : std::is_same_v<FeatureType, FVivoxVoiceChatChannelToken> ? TEXT("UE 4.23's VivoxVoiceChat") : TEXT("FVivox")), *Issuer, *Domain, TokenLifetimeSeconds, Count);
}

FVivoxVoiceChatToken::FVivoxVoiceChatToken(const FString& InIssuer, const FString& InDomain, const FString& InKey, int32_t InTokenLifetimeSeconds)
    : Issuer(InIssuer)
    , Domain(InDomain)
    , Key(InKey)
    , TokenLifetimeSeconds(InTokenLifetimeSeconds > 0 ? InTokenLifetimeSeconds : 300)
{
}

void FVivoxVoiceChatToken::GenerateClientLoginToken(const FString& PlayerName, FString& OutToken)
{
    FString Description;
    OutToken = GenerateToken(L"login", FString::Printf(TEXT("sip:%s@%s"), *PlayerName, *Domain), FString(), Description);
    UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: the game mode asked for %s's login token: %s"), *PlayerName, *Description);
}

void FVivoxVoiceChatToken::GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, FString& OutToken)
{
    // The URI the client will join (FVivox's channel URI, 7.00 0x999620): a name that starts with "sip:", in any case,
    // as it is, else sip:<name>@<domain>.
    const FString To = ChannelName.StartsWith(TEXT("sip:"), ESearchCase::IgnoreCase) ? ChannelName : FString::Printf(TEXT("sip:%s@%s"), *ChannelName, *Domain);
    FString Description;
    OutToken = GenerateToken(L"join", FString::Printf(TEXT("sip:%s@%s"), *PlayerName, *Domain), To, Description);
    UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: the game mode asked for %s's join token for %s: %s"), *PlayerName, *ChannelName, *Description);
}

FString FVivoxVoiceChatToken::GenerateToken(const wchar_t* Action, const FString& From, const FString& To, FString& OutDescription)
{
    // As the backend's own (Core-Backend vivox/tokens.js): exp now plus the lifetime, vxi the time in microseconds or
    // one past the last.
    const int64_t Now = FDateTime::UtcNow().ToUnixTimestampMilliseconds();
    LastSerial = FMath::Max(Now * 1000, LastSerial + 1);
    FString Payload = FString::Printf(TEXT("{\"iss\":%s,\"exp\":%lld,\"vxa\":%s,\"vxi\":%lld,\"f\":%s"), *JsonString(Issuer), Now / 1000 + TokenLifetimeSeconds,
        *JsonString(Action), LastSerial, *JsonString(From));
    if (!To.IsEmpty())
    {
        Payload += FString::Printf(TEXT(",\"t\":%s"), *JsonString(To));
    }
    Payload.AppendChar(L'}');

    const FString Signed = TEXT("e30.") + Base64Url(Payload);
    uint8_t Digest[32] = {};
    if (!HmacSha256(Key, Signed, Digest))
    {
        OutDescription = Payload + TEXT(" not signed (Windows' HMAC-SHA256 failed), so no token");
        return FString();
    }
    const FString Signature = Base64Url(Digest, sizeof(Digest));
    // The payload and the signature's start, as the backend logs a token: enough to check it with the key, not to use it.
    OutDescription = FString::Printf(TEXT("%s signature %s..."), *Payload, *Signature.Left(6));
    return FString::Printf(TEXT("%s.%s"), *Signed, *Signature);
}

FVivoxVoiceChatChannelToken::FVivoxVoiceChatChannelToken(const FString& InIssuer, const FString& InDomain, const FString& InKey, int32_t InTokenLifetimeSeconds)
    : Signer(InIssuer, InDomain, InKey, InTokenLifetimeSeconds)
{
}

FString FVivoxVoiceChatChannelToken::AccountUri(const FString& PlayerName) const
{
    return FString::Printf(TEXT("sip:.%s.%s.@%s"), *Signer.GetIssuer(), *PlayerName, *Signer.GetDomain());
}

FString FVivoxVoiceChatChannelToken::GenerateClientLoginToken(const FString& PlayerName)
{
    FString Description;
    const FString Token = Signer.GenerateToken(L"login", AccountUri(PlayerName), FString(), Description);
    UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: the game mode asked for %s's login token: %s"), *PlayerName, *Description);
    return Token;
}

FString FVivoxVoiceChatChannelToken::GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, EVoiceChatChannelType ChannelType, const TOptional<FVoiceChatChannel3dProperties>& Channel3dProperties)
{
    // FVivoxVoiceChat's channel URI: g non-positional, d positional, e echo; 3D properties as Vivox's
    // "!p-<audible distance>-<conversational distance>-<rolloff>-<model>" (8.30 0x3F0D7B0).
    const wchar_t* TypeString = ChannelType == EVoiceChatChannelType::Positional ? L"d" : ChannelType == EVoiceChatChannelType::Echo ? L"e" : L"g";
    FString Properties;
    if (Channel3dProperties.IsSet())
    {
        const FVoiceChatChannel3dProperties& Value = Channel3dProperties.GetValue();
        Properties = FString::Printf(TEXT("!p-%d-%d-%.3f-%d"), Value.MaxDistance, Value.MinDistance, Value.Rolloff, static_cast<int32_t>(Value.AttenuationModel));
    }
    const FString To = FString::Printf(TEXT("sip:confctl-%s-%s.%s%s@%s"), TypeString, *Signer.GetIssuer(), *ChannelName, *Properties, *Signer.GetDomain());
    FString Description;
    const FString Token = Signer.GenerateToken(L"join", AccountUri(PlayerName), To, Description);
    UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: the game mode asked for %s's join token for %s: %s"), *PlayerName, *ChannelName, *Description);
    return Token;
}

void FVivoxVoiceChatChannelToken::GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, EVoiceChatChannelType ChannelType, FOnVoiceChatTokenComplete OnComplete)
{
    // Signed here and now, so OnComplete runs before the call returns; the game's instance holds its player controller
    // weakly and sends the token to it.
    const FString Token = GenerateClientJoinToken(PlayerName, ChannelName, ChannelType, TOptional<FVoiceChatChannel3dProperties>());
    OnComplete.ExecuteIfBound(Token, Token.IsEmpty() ? FString(TEXT("Token signing failed")) : FString());
}

FVivoxVoiceChatClientIPToken::FVivoxVoiceChatClientIPToken(const FString& InIssuer, const FString& InDomain, const FString& InKey, int32_t InTokenLifetimeSeconds)
    : Channel(InIssuer, InDomain, InKey, InTokenLifetimeSeconds)
{
}

FString FVivoxVoiceChatClientIPToken::GenerateClientLoginToken(const FString& PlayerName)
{
    return Channel.GenerateClientLoginToken(PlayerName);
}

void FVivoxVoiceChatClientIPToken::GenerateClientJoinToken(const FString& PlayerName, const FString& /*ClientIP*/, const FString& ChannelName, EVoiceChatChannelType ChannelType, FOnVoiceChatTokenComplete OnComplete)
{
    Channel.GenerateClientJoinToken(PlayerName, ChannelName, ChannelType, MoveTemp(OnComplete));
}

FString FVivoxVoiceChatClientIPToken::GenerateClientJoinToken(const FString& PlayerName, const FString& ChannelName, EVoiceChatChannelType ChannelType, const TOptional<FVoiceChatChannel3dProperties>& Channel3dProperties)
{
    return Channel.GenerateClientJoinToken(PlayerName, ChannelName, ChannelType, Channel3dProperties);
}

#if WITH_SERVER_CODE
static constexpr float VivoxSigningAskInterval = 30.0f;

// The backend's Vivox signing, and the feature registered with it.
static void AskForVivoxSigning(bool bVivoxVoiceChat)
{
    // The key stays with the backend until a dedicated server asks for it, and only in this process's memory after.
    BackendRequest::GetJson(TEXT("Vivox signing"), TEXT("/core/api/voice/vivox/signing"), FFortMcpConfig::DedicatedServerClientId, FFortMcpConfig::DedicatedServerClientSecret,
        [bVivoxVoiceChat](uint32_t Status, const FString& Body)
    {
        const FString Issuer = BackendRequest::JsonField(Body, L"issuer");
        const FString Domain = BackendRequest::JsonField(Body, L"domain");
        const FString Key = BackendRequest::JsonField(Body, L"key");
        const FString Algorithm = BackendRequest::JsonField(Body, L"algorithm");
        const int32_t TokenLifetimeSeconds = FCString::Atoi(*BackendRequest::JsonField(Body, L"tokenLifetimeSeconds"));
        const bool bEnabled = Status == 200 && BackendRequest::JsonField(Body, L"enabled").Equals(TEXT("true"));
        // The backend is away or starting: asked again, or no match of this server would have voice chat.
        if (Status == 0 || Status >= 500)
        {
            UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: not registered yet, the backend's Vivox signing is unanswered (HTTP %u); asked again in %.0f s"), Status, VivoxSigningAskInterval);
            GameThread::Enqueue([bVivoxVoiceChat]()
            {
                // The timer manager is the game instance's, so a map loaded meanwhile leaves the timer be.
                if (UWorld* const World = GWorld)
                {
                    FTimerHandle AskTimer;
                    World->GetTimerManager().SetTimer(AskTimer, FTimerDelegate::CreateLambda([bVivoxVoiceChat]() { AskForVivoxSigning(bVivoxVoiceChat); }), VivoxSigningAskInterval, false);
                }
            });
            return;
        }
        if (!bEnabled || Issuer.IsEmpty() || Domain.IsEmpty() || Key.IsEmpty() || (!Algorithm.IsEmpty() && !Algorithm.Equals(TEXT("HMAC-SHA256"))))
        {
            UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: not registered, the backend's Vivox signing is %s (HTTP %u); the game mode sends no voice login, as before"),
                Status == 200 && !bEnabled ? L"switched off" : Status != 200 ? L"unavailable" : L"incomplete", Status);
            return;
        }
        GameThread::Enqueue([bVivoxVoiceChat, Issuer, Domain, Key, TokenLifetimeSeconds]()
        {
            if (bVivoxVoiceChat && Natives::bVoiceChatTokenJoinTakesClientIP)
            {
                RegisterFeature<FVivoxVoiceChatClientIPToken>(Issuer, Domain, Key, TokenLifetimeSeconds);
            }
            else if (bVivoxVoiceChat)
            {
                RegisterFeature<FVivoxVoiceChatChannelToken>(Issuer, Domain, Key, TokenLifetimeSeconds);
            }
            else
            {
                RegisterFeature<FVivoxVoiceChatToken>(Issuer, Domain, Key, TokenLifetimeSeconds);
            }
        });
    });
}
#endif

void FVivoxVoiceChatTokenModule::StartupModule()
{
#if WITH_SERVER_CODE
    static bool bStarted = false;
    if (bStarted)
    {
        return;
    }
    bStarted = true;

    // Only where the build's clients can reach Core's Vivox: 5.10 (CL-4225813) is the first build whose FVivox::Connect
    // reads [Vivox] ServerUrl and Domain from the game ini (7.00 0x999130; this line is its complaint without them). 1.7.2
    // to 5.0 have Epic's server built in, so the backend points only 5.10 and later at its emulator.
    // 8.20 (CL-5625478) to 8.40 have UE 4.23's VivoxVoiceChat instead, which reads [VoiceChat.Vivox] from the engine ini
    // (8.30 0xBCDCE0, this line its complaint) and whose game mode calls the feature with channel types; 8.00 is FVivox.
    static constexpr wchar_t VivoxConfigLine[] = L"[Vivox] ServerUrl or Domain is not set";
    static constexpr wchar_t VivoxVoiceChatConfigLine[] = L"[VoiceChat.Vivox] ServerUrl, Domain, or Issuer is not set";
    // 14.50 (CL-14643651) has neither line: Vivox is out of the exe, which only has EOSVoiceChat.
    const bool bFVivox = Finder::FindReadOnly(VivoxConfigLine, sizeof(VivoxConfigLine) - sizeof(wchar_t));
    const bool bVivoxVoiceChat = !bFVivox && Finder::FindReadOnly(VivoxVoiceChatConfigLine, sizeof(VivoxVoiceChatConfigLine) - sizeof(wchar_t));
    if (!bFVivox && !bVivoxVoiceChat)
    {
        UE_LOG(LogOnlineVoice, Log, TEXT("VoiceChatToken: this build has no Vivox that takes its server from the game's settings (before 5.10 Epic's server is built in, 14.50 has no Vivox at all), so no feature is registered"));
        return;
    }
    // And where its game mode asks for the feature (1.7.2 on), which is where its lookups give the registry.
    if (!Finder::ResolveModularFeaturesLive())
    {
        return;
    }

    AskForVivoxSigning(bVivoxVoiceChat);
#endif
}
