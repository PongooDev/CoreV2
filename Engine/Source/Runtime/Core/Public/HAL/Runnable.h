#pragma once

#include <cstdint>

// Epic's FRunnable (HAL/Runnable.h): the work an FRunnableThread runs. Init on the new thread first (false: Run is
// skipped), then Run, then Exit. Stop asks Run to return early.
class FRunnable
{
public:
    virtual bool Init()
    {
        return true;
    }

    virtual uint32_t Run() = 0;

    virtual void Stop()
    {
    }

    virtual void Exit()
    {
    }

    virtual ~FRunnable() = default;
};
