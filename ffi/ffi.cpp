#include "ffi.h"

extern "C"
{
    // -----------------------------------------------------------------------------
    // Database FFI Bindings
    // Contexts Start
    // Database Context Start
    // -----------------------------------------------------------------------------

    /**
     * Check Connection Status
     */
    Status ConnectionStatus_(Database *db)
    {
        if (db->IsConnected())
            return Status::HEALTHY;

        return Status::LOST;
    }

    /**
     * Write to db
     */
    void Execute_(Database *db, const char *query)
    {
        if (!db->IsConnected())
            return;

        db->Execute(query);
    }

    /**
     * Read from db
     */
    Database::Response Read_(Database *db, const char *table, const char **columns, size_t columns_size, const char **conditions, size_t conditions_size)
    {
        Database::Response res{};

        if (!db->IsConnected())
            return res;

        res = db->Read(table, columns, columns_size, conditions, conditions_size);
        return res;
    }

    // -----------------------------------------------------------------------------
    // Database Context End
    // Contexts End
    // -----------------------------------------------------------------------------
}