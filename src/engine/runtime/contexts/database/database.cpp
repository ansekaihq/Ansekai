#include "engine/runtime/contexts/database/database.hpp"

/**
 * Usings
 */
using Database = engine::runtime::contexts::database::Database;

/**
 * Read Function
 */
Database::Response Database::Read(const char *table, const char **columns, size_t columns_size, const char **conditions, size_t conditions_size)
{
    // We should make linked list
    // Pointer's pointer is not makesense
    Database::Response res;
    res.size = 0;

    if (columns_size != conditions_size)
        return res;
}