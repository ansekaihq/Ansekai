#pragma once

/**
 * Internal Anteiku modules
 */
#include "engine/runtime/contexts/database/database.hpp"

/**
 * Usings
 */
using Database = engine::runtime::contexts::database::Database;

#ifdef __cplusplus
extern "C"
{
#endif
    // -----------------------------------------------------------------------------
    // Database FFI Bindings
    // Contexts Start
    // Database Context Start
    // -----------------------------------------------------------------------------
    /**
     * Enums
     */
    enum class Status : int
    {
        HEALTHY = 0,
        LOST = 1
    };

    /**
     * Check Connection Status
     */
    Status ConnectionStatus_(Database *db);

    /**
     * Not Completed Just Definitions
     */
    void Write_(Database *db);
    void Read_();
    // -----------------------------------------------------------------------------
    // Database Context End
    // Contexts End
    // -----------------------------------------------------------------------------

#ifdef __cplusplus
}
#endif