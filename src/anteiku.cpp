#include "anteiku.hpp"

/**
 * Variable Initialization
 */
config::Config *Anteiku::config_;
engine::Engine *Anteiku::engine_;

/**
 * Engine initialization
 */
void Anteiku::Init()
{
    Anteiku::config_ = new config::Config();
    // Take automatically thread count on the machine
    Anteiku::config_->SetConcurrentThreadCount(0);
    // Enable logs
    Anteiku::config_->SetLogging(true);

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