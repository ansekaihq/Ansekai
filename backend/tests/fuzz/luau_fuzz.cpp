#include "machine.hpp"

#include <cstddef>
#include <cstdint>
#include <string>

// Any code a developer can save runs in the sandbox of a game: it may not crash the server, reach outside its machine
// or hold more time and memory than a machine gets. The dictionary and the seeds lead the fuzzer to the API and the libraries
extern "C" int LLVMFuzzerTestOneInput(const uint8_t *data, std::size_t size)
{
    if (size > 4096)
    {
        return 0;
    }

    std::string code(reinterpret_cast<const char *>(data), size);

    // The code at the top, and once more in the ticks, where a loop spends its life
    fuzz::run_loop(code + "\nansekai.tick(function(ctx, seconds)\n" + code + "\nend)\n", 3, 1.0 / 60);

    return 0;
}
