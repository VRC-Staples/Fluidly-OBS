#pragma once

#include <obs-module.h>

void fluidly_defaults(obs_data_t *settings);

// Returns a new property tree. current is optional and borrowed only for this call.
obs_properties_t *fluidly_properties(obs_data_t *current);
