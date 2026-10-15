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
    // ======= TESTS =======
    engine::runtime::contexts::database::Database *db = new engine::runtime::contexts::database::Database();
    db->Init(); // Test For DB
    auto res = db->Read("anteiku.test_table", std::vector<const char *>{"colon"}.data(), 2, std::vector<const char *>{"value"}.data(), 2);

    for (int i = 0; i < res.size; ++i)
    {
        switch (res.pair[i].type_)
        {
        case engine::runtime::contexts::database::Database::DataType::TypeText:
            std::cout << (res.pair + i)->value_.text_data << std::endl;
            break;

        case engine::runtime::contexts::database::Database::DataType::TypeUndefined:
            std::cout << "D: " << (res.pair + i)->value_.text_data << std::endl;
            break;
        }
    }

    // ===== TESTS END =====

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