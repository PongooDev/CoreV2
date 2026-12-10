#pragma once

#include "HAL/PlatformAtomics.h"
#include "Templates/UnrealTemplate.h"

// Epic's EQueueMode (Containers/Queue.h): one producer and one consumer, or many producers and one consumer.
enum class EQueueMode
{
    Mpsc,
    Spsc,
};

// Epic's TQueue (Containers/Queue.h): an unbounded lock-free FIFO, a linked list with a dummy node. Enqueue on the
// producer side(s), Dequeue / Peek / Pop / IsEmpty on the one consumer. Its nodes are on Core's heap.
template <typename ItemType, EQueueMode Mode = EQueueMode::Spsc>
class TQueue
{
public:
    TQueue()
    {
        Head = Tail = new TNode();
    }

    ~TQueue()
    {
        while (Tail != nullptr)
        {
            TNode* Node = Tail;
            Tail = Tail->NextNode;
            delete Node;
        }
    }

    TQueue(const TQueue&) = delete;
    TQueue& operator=(const TQueue&) = delete;

    bool Dequeue(ItemType& OutItem)
    {
        TNode* Popped = Tail->NextNode;
        if (Popped == nullptr)
        {
            return false;
        }
        OutItem = MoveTemp(Popped->Item);
        TNode* OldTail = Tail;
        Tail = Popped;
        Tail->Item = ItemType();
        delete OldTail;
        return true;
    }

    void Empty()
    {
        while (Pop());
    }

    bool Enqueue(const ItemType& Item)
    {
        return EnqueueNode(new TNode(Item));
    }

    bool Enqueue(ItemType&& Item)
    {
        return EnqueueNode(new TNode(MoveTemp(Item)));
    }

    bool IsEmpty() const
    {
        return Tail->NextNode == nullptr;
    }

    bool Peek(ItemType& OutItem) const
    {
        if (Tail->NextNode == nullptr)
        {
            return false;
        }
        OutItem = Tail->NextNode->Item;
        return true;
    }

    bool Pop()
    {
        TNode* Popped = Tail->NextNode;
        if (Popped == nullptr)
        {
            return false;
        }
        TNode* OldTail = Tail;
        Tail = Popped;
        Tail->Item = ItemType();
        delete OldTail;
        return true;
    }

private:
    struct TNode
    {
        TNode* volatile NextNode = nullptr;
        ItemType Item;

        TNode() = default;

        explicit TNode(const ItemType& InItem)
            : Item(InItem)
        {
        }

        explicit TNode(ItemType&& InItem)
            : Item(MoveTemp(InItem))
        {
        }
    };

    bool EnqueueNode(TNode* NewNode)
    {
        if constexpr (Mode == EQueueMode::Mpsc)
        {
            TNode* OldHead = static_cast<TNode*>(FPlatformAtomics::InterlockedExchangePtr(reinterpret_cast<void* volatile*>(&Head), NewNode));
            FPlatformAtomics::InterlockedExchangePtr(reinterpret_cast<void* volatile*>(&OldHead->NextNode), NewNode);
        }
        else
        {
            TNode* OldHead = Head;
            Head = NewNode;
            // Epic's FPlatformMisc::MemoryBarrier: the node's item is written before the consumer can reach it.
            _mm_sfence();
            OldHead->NextNode = NewNode;
        }
        return true;
    }

    alignas(16) TNode* volatile Head;
    TNode* Tail;
};
