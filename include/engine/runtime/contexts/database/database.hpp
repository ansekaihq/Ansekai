#pragma once

/**
 * Sys modules
 */
#include <fmt/core.h>
#include <fmt/color.h>

#include <format>
#include <iostream>

#include <vector>
#include <unordered_map>

#include <cassandra.h>
#include "Dotenv/Dotenv.hpp"

/**
 * Internal Anteiku modules
 */
#include "engine/runtime/log/log.hpp"

namespace engine::runtime::contexts::database
{
    class Database
    {
    public:
        Database();

        /**
         * Init Function
         */
        bool Init();

        /**
         * Read Prepares
         */
        enum class DataType
        {
            TypeUuid,
            TypeChar,
            TypeText,
            TypeInt64,
            TypeInt32,
            TypeInt16,
            TypeBool,
            TypeUndefined // Save As Text
        };

        union DataValue
        {
            CassUuid uuid_data_;

            const char *text_data;

            cass_int8_t int8_data;
            cass_int64_t int64_data_;
            cass_int32_t int32_data_;
            cass_int16_t int16_data_;

            cass_bool_t bool_data_;
        };

        struct Column
        {
            const char *key_;
            DataType type_;
            DataValue value_;
        };

        struct Row
        {
            Column *columns;
            size_t column_size;
        };

        struct Response
        {
            Row *rows;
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

        /**
         * Check if still connection alive
         */
        bool IsConnected();

    private:
        const inline static std::string_view kName = "[DATABASE]";

        Dotenv *env_;

        CassFuture *future_ = NULL;
        CassCluster *cluster_ = cass_cluster_new();
        CassSession *session_ = cass_session_new();
    };
}