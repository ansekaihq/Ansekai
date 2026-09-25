#include "anteiku.hpp"

/**
 * Variable Initialization
 */
engine::Engine *Anteiku::engine_;

/**
 * Engine initialization
 */
void Anteiku::Init()
{
    // Take automatically thread count on the machine
    config::Config::SetConcurrentThreadCount(0);
    // Enable logs
    config::Config::SetLogging(true);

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