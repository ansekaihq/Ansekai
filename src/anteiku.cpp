#include "anteiku.hpp"

/**
 * Usings
 */
using Config = config::Config;

/**
 * Variable Initialization
 */
engine::Engine *Anteiku::engine_;

/**
 * Engine initialization
 */
void Anteiku::Init()
{
    if (!sys::unix::Uring::CheckKernelSupportedUringCalls())
        return;

    // Set Zero Copy is supported or not
    Config::SetZeroCopyRX(sys::unix::Nic::CheckNICIsSupportedZCRX());

    // Send zero for taking automatically thread count on the machine
    Config::SetConcurrentThreadCount(2);
    // Enable logs
    Config::SetLogging(true);
    // Set Queue Depth For Uring
    Config::SetQueueDepth(0); // Default value is 4096

    // Engine
    Anteiku::engine_ = new engine::Engine();
    Anteiku::engine_->Init();
}

int main()
{
    // Init Anteiku
    Anteiku::Init();

    return 0;
}