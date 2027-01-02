#include "pch.h"
#include "GameFeatureAction_AddComponents.h"
#include "Finder.h"
#include "Hooks.h"
#include "Logging/LogMacros.h"
#include "Templates/Casts.h"
#include "UObject/Class.h"
#include "UObject/UObjectGlobals.h"
#include "UObject/UnrealType.h"

DEFINE_LOG_CATEGORY_STATIC(LogGameFeatures, Log, All);

void UGameFeatureAction_AddComponents::Hook()
{
#if WITH_SERVER_CODE
    // Epic's AddToWorld takes an entry for (bIsServer && bServerComponent) || (bIsClient && bClientComponent). The client build
    // has the constants in: 16.30 (CL-16163563, 0x186FB0F) tests bClientComponent alone. A component for servers only was never
    // added (FortControllerComponent_ConversationHistory of FortniteConversation), one for clients only was (the bosses' music).
    // It is an inlined constant in the middle of the function, so there is no stripped call to restore.
    if (!UObjectInitialized() || !StaticClass())
    {
        return;
    }
    const UScriptStruct* const Entry = FindObject<UScriptStruct>(nullptr, L"/Script/GameFeatures.GameFeatureComponentEntry");
    const UBoolProperty* const Client = Entry ? Cast<UBoolProperty>(Entry->FindPropertyByName(FName(L"bClientComponent", FNAME_Find))) : nullptr;
    const UBoolProperty* const Server = Entry ? Cast<UBoolProperty>(Entry->FindPropertyByName(FName(L"bServerComponent", FNAME_Find))) : nullptr;
    if (!Client || !Server || Client->GetOffset_ForInternal() != Server->GetOffset_ForInternal() || Client->ByteOffset != Server->ByteOffset)
    {
        return;
    }
    uint8_t* const Site = Finder::GameFeatureActionAddComponentsNetSideTest(Client->GetOffset_ForInternal() + Client->ByteOffset, Client->FieldMask);
    if (!Site)
    {
        UE_LOG(LogGameFeatures, Log, TEXT("UGameFeatureAction_AddComponents: AddToWorld's test of bClientComponent wasn't found, the plugins' components for servers only aren't added"));
        return;
    }
    const uint8_t ServerMask[] = { Server->FieldMask };
    Hooks::WriteBytes(L"UGameFeatureAction_AddComponents::AddToWorld (bServerComponent)", Site, ServerMask);
#endif
}
