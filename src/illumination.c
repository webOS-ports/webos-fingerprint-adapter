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

#include <errno.h>
#include <fcntl.h>
#include <unistd.h>

#include "illumination.h"

#define BACKLIGHT_DIR	"/sys/class/backlight"
#define HBM_NODE		"local_hbm_mode"

/*
 * A few frames at 60 Hz: the write returns before the panel is lit. Switching
 * it off sooner than that can go wrong too: the Pixel 9a's panel driver lights
 * it in two stages, and lights it again after an off in between.
 */
#define SETTLE_MS		50

struct illumination {
	gchar *path;
	guint settle_id;
	/* switch off instead of reporting it lit once it has settled */
	gboolean off_pending;
	illumination_cb cb;
	void *user_data;
};

static gboolean write_node(const char *path, gboolean on)
{
	int fd = open(path, O_WRONLY | O_CLOEXEC);
	ssize_t written;

	if (fd < 0) {
		g_warning("Cannot open %s: %s", path, g_strerror(errno));
		return FALSE;
	}

	do {
		written = write(fd, on ? "1" : "0", 1);
	} while (written < 0 && errno == EINTR);

	if (written != 1)
		g_warning("Cannot write %s: %s", path, g_strerror(errno));

	close(fd);
	return written == 1;
}

struct illumination *illumination_create(const char *backlight_dir,
                                         illumination_cb cb, void *user_data)
{
	const char *base = backlight_dir ? backlight_dir : BACKLIGHT_DIR;
	struct illumination *light = NULL;
	const gchar *name;
	GDir *dir;

	dir = g_dir_open(base, 0, NULL);
	if (!dir)
		return NULL;

	while (!light && (name = g_dir_read_name(dir))) {
		gchar *path = g_build_filename(base, name, HBM_NODE, NULL);

		if (g_file_test(path, G_FILE_TEST_EXISTS)) {
			light = g_new0(struct illumination, 1);
			light->path = path;
			light->cb = cb;
			light->user_data = user_data;
		} else {
			g_free(path);
		}
	}

	g_dir_close(dir);

	/* a crash may have left it on */
	if (light)
		illumination_off(light);

	return light;
}

void illumination_free(struct illumination *light)
{
	if (!light)
		return;

	if (light->settle_id) {
		g_source_remove(light->settle_id);
		light->settle_id = 0;
		g_usleep(SETTLE_MS * 1000);
	}

	illumination_off(light);
	g_free(light->path);
	g_free(light);
}

static gboolean settled(gpointer user_data)
{
	struct illumination *light = user_data;

	light->settle_id = 0;

	if (light->off_pending) {
		light->off_pending = FALSE;
		write_node(light->path, FALSE);
	} else {
		light->cb(TRUE, light->user_data);
	}

	return G_SOURCE_REMOVE;
}

void illumination_request(struct illumination *light, gboolean on)
{
	gboolean lit;

	if (!light)
		return;

	if (!on) {
		illumination_off(light);
		light->cb(FALSE, light->user_data);
		return;
	}

	/* still on when the last request has not settled yet */
	lit = light->settle_id != 0;
	if (lit)
		g_source_remove(light->settle_id);

	light->settle_id = 0;
	light->off_pending = FALSE;

	if (lit || write_node(light->path, TRUE))
		light->settle_id = g_timeout_add(SETTLE_MS, settled, light);
	else
		light->cb(FALSE, light->user_data);
}

void illumination_off(struct illumination *light)
{
	if (!light)
		return;

	if (light->settle_id)
		light->off_pending = TRUE;
	else
		write_node(light->path, FALSE);
}

// vim:ts=4:sw=4:noexpandtab
