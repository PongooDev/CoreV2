#include "pch.h"
#include "Components/ActorComponent.h"
#include "Finder.h"
#include "ReflectionParams.h"

void UActorComponent::SetComponentTickEnabled(bool bEnabled)
{
    Reflection::FParams Params(FindStaticFunction_SetComponentTickEnabled(), true);
    Params.Set(L"bEnabled", bEnabled);
    Params.Call(this);
}

static void (*ActorComponentSetCanEverAffectNavigation)(UActorComponent* This, bool bRelevant) = nullptr;

// By its whole start (14.20 CL-14384759 0x4AC49E0, 21.40 0x1511FDE50 the same flow): the flag compared with bRelevant, put in its
// byte, then bRegistered tested.
static void ResolveSetCanEverAffectNavigation()
{
    static bool bLooked = false;
    if (bLooked)
    {
        return;
    }
    bLooked = true;
    static constexpr int32_t Pattern[] = { 0x40, 0x53, 0x48, 0x83, 0xEC, 0x20, 0x48, 0x8B, 0xD9, 0x0F, 0xB6, 0x89, -1, -1, -1, -1, 0x0F, 0xB6, 0xC1, 0xC0, 0xE8, -1, 0x24, 0x01, 0x3A, 0xC2, 0x74, -1,
        0x80, 0xE1, -1, 0xC0, 0xE2, -1, 0x0A, 0xCA, 0xF6, 0x83, -1, -1, -1, -1, 0x01, 0x88, 0x8B };
    uintptr_t Found = 0;
    for (uintptr_t Address = Finder::TextBegin(); Address + std::size(Pattern) <= Finder::TextEnd(); ++Address)
    {
        size_t Index = 0;
        while (Index < std::size(Pattern) && (Pattern[Index] < 0 || reinterpret_cast<const uint8_t*>(Address)[Index] == Pattern[Index]))
        {
            ++Index;
        }
        if (Index == std::size(Pattern))
        {
            if (Found)
            {
                return;
            }
            Found = Address;
        }
    }
    ActorComponentSetCanEverAffectNavigation = reinterpret_cast<decltype(ActorComponentSetCanEverAffectNavigation)>(Found);
}

bool UActorComponent::SetCanEverAffectNavigation(bool bRelevant)
{
    ResolveSetCanEverAffectNavigation();
    if (!ActorComponentSetCanEverAffectNavigation)
    {
        return false;
    }
    ActorComponentSetCanEverAffectNavigation(this, bRelevant);
    return true;
}
