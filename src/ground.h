#pragma once
#include "dust.h"
#include "game.h"
namespace ground {
bool under(game::Ent vehicle, V3 at, dust::Rule& out, uint32_t& material);
bool wet();
} // namespace ground
