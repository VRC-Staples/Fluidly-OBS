// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <obs-module.h>
#include "Routing.h"

namespace fluidly {
void inputDefaults(obs_data_t* settings, bool visual);
void inputProperties(obs_properties_t* props, obs_data_t* current, bool visual);
Route audioRoute(obs_data_t* settings);
Route trackRoute(obs_data_t* settings);
}
