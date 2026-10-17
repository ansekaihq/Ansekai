#include "anteiku.hpp"

/**
 * Usings
 */
using Config = config::Config;
using HugePages = sys::unix::huge_pages::HugePages;

/**
 * Variable Initialization
 */
engine::Engine *Anteiku::engine_;

/**
 * Engine initialization
 */
void Anteiku::Init()
{
    // Test For FFI
    void *handle = dlopen("./plugins/test/target/debug/librust_plugin.so", RTLD_LAZY);
    if (!handle)
    {
        std::cout << "err: " << dlerror() << std::endl;
    }

    dlerror();

    StartPluginFn start_plugin = (StartPluginFn)dlsym(handle, "StartPlugin");

    char *error = dlerror();
    if (error != nullptr)
    {
        std::cerr << "err (dlsym): " << error << std::endl;
        dlclose(handle);
    }

    std::cout << "[C++] StartPlugin is running..." << std::endl;

    engine::runtime::contexts::database::Database *db = new engine::runtime::contexts::database::Database();
    db->Init();

    start_plugin(db);
    // End For Test FFI

    if (!sys::unix::Uring::CheckKernelSupportedUringCalls())
        return;

    if (HugePages::NrHugePages() == 0)
    {
        fmt::println("{} 0 pages detected in the system for Huge Pages (2 KB pages are required); Huge Pages is being disabled!",
                     fmt::format(fg(fmt::color::red) | fmt::emphasis::bold, "{}", kName));
    }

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