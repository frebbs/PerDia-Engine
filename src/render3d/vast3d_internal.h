/* =============================================================================
 * render3d/vast3d_internal.h: what the vast-scale camera's files share
 *
 * Not for games: render3d/vast3d.h is the header to include. The camera's
 * tick (vast3d.c) hands a tick of a flight to the flight's file.
 * ============================================================================= */
#pragma once

#include "render3d/vast3d.h"

/* One tick of 'dt' seconds of the camera's flight (c->flight.active): the
 * eased clock on, the target, distance and turn from the path; at its end the
 * camera exactly on the flight's goal, and the flight over. vast3d_fly.c. */
void vast3_flight_tick(Vast3Camera *c, float dt);
