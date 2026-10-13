#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

#include <cassandra.h>

/**
 * Internal Anteiku modules
 */

namespace engine::runtime::contexts::database
{
    class Database
    {
    public:
        Database();

        /**
         * Read Prepares
         */
        enum class DataType
        {
            TypeChar,
            TypeInt64,
            TypeInt32,
            TypeInt16,
            TypeBool
        };

        union DataValue
        {
            const char *char_data_;

            int64_t int64_data_;
            int32_t int32_data_;
            int16_t int16_data_;

            bool bool_data_;
        };

        struct Pair
        {
            const char *key_;
            DataType type_;
            DataValue value_;
        };

        struct Response
        {
            Pair *pair;
            size_t size;
        };

        /**
         * Read Function
         */
        Response Read(const char *table, const char **columns, size_t columns_size, const char **conditions, size_t conditions_size);

        /**
         * Write Function
         */
        bool Write();
        // bool WriteAsBatch();

        /**
         * Delete Function
         */
        bool Delete();
    };
}
