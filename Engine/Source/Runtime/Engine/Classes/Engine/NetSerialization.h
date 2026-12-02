#pragma once

#include "Misc/CoreMiscDefines.h"
#include "ObjectLayout.h"
#include "Reflection.h"

struct FFastArraySerializerItem
{
    DefineUnrealStruct(FFastArraySerializerItem, Engine)
    DefineUProperty(int32_t, ReplicationID)
    DefineUProperty(int32_t, ReplicationKey)
};

struct FFastArraySerializer
{
    DefineNativeMember(int32_t, IDCounter, FFastArraySerializer_IDCounter)

public:
    // UE 4.20+: right after IDCounter.
    int32_t& GetNative_ArrayReplicationKey() const { return *reinterpret_cast<int32_t*>(reinterpret_cast<uintptr_t>(this) + Natives::FFastArraySerializer_IDCounter + sizeof(int32_t)); }
    __declspec(property(get = GetNative_ArrayReplicationKey)) int32_t ArrayReplicationKey;

    void MarkItemDirty(FFastArraySerializerItem& Item)
    {
        if (Item.ReplicationID == INDEX_NONE)
        {
            IDCounter = IDCounter + 1;
            Item.ReplicationID = IDCounter;
            if (IDCounter == INDEX_NONE)
            {
                IDCounter = IDCounter + 1;
            }
        }

        Item.ReplicationKey = Item.ReplicationKey + 1;
        MarkArrayDirty();
    }

    void MarkArrayDirty();
};
