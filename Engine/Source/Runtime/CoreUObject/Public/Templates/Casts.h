#pragma once

#include "UObject/Class.h"

// Properties (UProperty, an FProperty from UE 4.25) are cast by their field class's cast flags, as Epic's CastField.
template <class To, class From>
To* Cast(From* Src)
{
    if constexpr (requires { To::StaticClassCastFlags; })
    {
        return Src && Src->GetClass()->HasAnyCastFlag(To::StaticClassCastFlags) ? static_cast<To*>(Src) : nullptr;
    }
    else
    {
        return Src && Src->IsA(To::StaticClass()) ? static_cast<To*>(Src) : nullptr;
    }
}

template <class To, class From>
const To* Cast(const From* Src)
{
    if constexpr (requires { To::StaticClassCastFlags; })
    {
        return Src && Src->GetClass()->HasAnyCastFlag(To::StaticClassCastFlags) ? static_cast<const To*>(Src) : nullptr;
    }
    else
    {
        return Src && Src->IsA(To::StaticClass()) ? static_cast<const To*>(Src) : nullptr;
    }
}
