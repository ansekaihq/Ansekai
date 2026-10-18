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
    Status ConnectionStatus(Database *db)
    {
        if (db->IsConnected())
            return Status::HEALTHY;

        return Status::LOST;
    }

    /**
     * Write to db
     */
    void Write(Database *db)
    {
        if (!db->IsConnected())
            return;

        db->Write();
    }

    // -----------------------------------------------------------------------------
    // Database Context End
    // Contexts End
    // -----------------------------------------------------------------------------
}