/* @@@LICENSE
*
* Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
*
* Licensed under the Apache License, Version 2.0 (the "License");
* you may not use this file except in compliance with the License.
* You may obtain a copy of the License at
*
* http://www.apache.org/licenses/LICENSE-2.0
*
* Unless required by applicable law or agreed to in writing, software
* distributed under the License is distributed on an "AS IS" BASIS,
* WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
* See the License for the specific language governing permissions and
* limitations under the License.
*
* LICENSE@@@ */

#ifndef ILLUMINATION_H_
#define ILLUMINATION_H_

#include <glib.h>

/**
 * Lights an optical under-display sensor with the panel's local high
 * brightness mode, while a finger is on it.
 */

struct illumination;

/* on: the sensor is lit; off: it is dark, or could not be lit */
typedef void (*illumination_cb)(gboolean on, void *user_data);

/* NULL when the panel has no local HBM switch below backlight_dir
 * (NULL for /sys/class/backlight) */
struct illumination *illumination_create(const char *backlight_dir,
                                         illumination_cb cb, void *user_data);

/* Turns the light off, without calling back; waits for one that is still
 * being lit */
void illumination_free(struct illumination *light);

/* Answered through the callback, for on once the panel has settled */
void illumination_request(struct illumination *light, gboolean on);

/* Turns the light off, without calling back; one that is still being lit goes
 * off once it has settled */
void illumination_off(struct illumination *light);

#endif

// vim:ts=4:sw=4:noexpandtab
