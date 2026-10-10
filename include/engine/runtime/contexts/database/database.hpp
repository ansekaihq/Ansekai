#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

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
         * Read Functions
         */
        // clang-format off
        struct String 
        {
            const char** data;
            size_t size;
        };
        String      ReadAsStr(std::string path); // Read As String

        struct I64 
        {
            const int64_t* data;
            size_t size;
        };
        I64         ReadAsI64(std::string path); // Read As I64

        struct Bool 
        {
            const bool* data;
            size_t size;
        };
        Bool        ReadAsBool(std::string path); // Read As Bool
        // clang-format on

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
