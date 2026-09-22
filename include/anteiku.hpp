#pragma once

#include "iostream"

#include <fmt/core.h>
#include <fmt/color.h>

#include "config/config.hpp"
#include "engine/engine.hpp"

class Anteiku
{
public:
    static void Init();

private:
    static config::Config *config_;
    static engine::Engine *engine_;
};