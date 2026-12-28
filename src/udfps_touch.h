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

#ifndef UDFPS_TOUCH_H
#define UDFPS_TOUCH_H

#include <glib.h>

/**
 * Watches the touchscreens for a finger on an under-display sensor, without
 * grabbing them. All coordinates are in display pixels.
 */
typedef struct UdfpsTouch UdfpsTouch;

/**
 * Callbacks for a finger on the sensor
 */
typedef struct {
    /**
     * Called when a finger is put on the sensor
     *
     * @param user_data User-provided data pointer
     * @param pointer_id ID of the finger
     * @param x Centre of the touch
     * @param y Centre of the touch
     * @param minor Short axis of the touch
     * @param major Long axis of the touch
     */
    void (*down)(gpointer user_data, gint32 pointer_id, float x, float y,
                 float minor, float major);

    /**
     * Called when the finger is lifted or moved off the sensor
     *
     * @param user_data User-provided data pointer
     * @param pointer_id ID of the finger
     * @param x Centre of the touch
     * @param y Centre of the touch
     * @param minor Short axis of the touch
     * @param major Long axis of the touch
     */
    void (*up)(gpointer user_data, gint32 pointer_id, float x, float y,
               float minor, float major);
} UdfpsTouchCallbacks;

/**
 * Create a watcher for a sensor, without starting it
 *
 * @param x Centre of the sensor
 * @param y Centre of the sensor
 * @param radius Radius of the sensor
 * @param callbacks Callback functions to be invoked
 * @param user_data User data to pass to callbacks
 * @return A new UdfpsTouch instance
 */
UdfpsTouch*
udfps_touch_new(gint32 x, gint32 y, gint32 radius,
                const UdfpsTouchCallbacks* callbacks, gpointer user_data);

/**
 * Start watching the touchscreens
 *
 * @param self The UdfpsTouch instance
 * @return TRUE on success, FALSE if there is no touchscreen
 */
gboolean
udfps_touch_start(UdfpsTouch* self);

/**
 * Stop watching. A finger that is still down is not reported as up.
 *
 * @param self The UdfpsTouch instance
 */
void
udfps_touch_stop(UdfpsTouch* self);

/**
 * Stop watching and free the instance
 *
 * @param self The UdfpsTouch instance, or NULL
 */
void
udfps_touch_free(UdfpsTouch* self);

#endif // UDFPS_TOUCH_H
