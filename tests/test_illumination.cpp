// Copyright (c) 2026 Herman van Hazendonk <github.com@herrie.org>
//
// SPDX-License-Identifier: Apache-2.0

#include <gtest/gtest.h>
#include <glib/gstdio.h>

#include <string>
#include <vector>

extern "C" {
#include "illumination.h"
}

class Illumination : public ::testing::Test {
protected:
	void SetUp() override {
		gchar *tmp = g_dir_make_tmp("illumination-XXXXXX", nullptr);
		ASSERT_NE(tmp, nullptr);
		dir = tmp;
		g_free(tmp);
		g_mkdir((dir + "/other").c_str(), 0755);
		g_mkdir((dir + "/panel").c_str(), 0755);
	}

	void TearDown() override {
		illumination_free(light);
		g_unlink(node().c_str());
		g_rmdir((dir + "/other").c_str());
		g_rmdir((dir + "/panel").c_str());
		g_rmdir(dir.c_str());
	}

	std::string node() const { return dir + "/panel/local_hbm_mode"; }

	std::string value() const {
		gchar *text = nullptr;
		g_file_get_contents(node().c_str(), &text, nullptr, nullptr);
		std::string result = text ? text : "";
		g_free(text);
		return result;
	}

	void create() {
		g_file_set_contents(node().c_str(), "1", -1, nullptr);
		light = illumination_create(dir.c_str(), report, this);
		ASSERT_NE(light, nullptr);
	}

	static void report(gboolean on, void *data) {
		static_cast<Illumination *>(data)->reports.push_back(on);
	}

	static void spin(int ms) {
		gint64 end = g_get_monotonic_time() + ms * 1000;
		while (g_get_monotonic_time() < end) {
			g_main_context_iteration(nullptr, FALSE);
			g_usleep(1000);
		}
	}

	std::string dir;
	struct illumination *light = nullptr;
	std::vector<gboolean> reports;
};

TEST_F(Illumination, NoSwitch) {
	EXPECT_EQ(illumination_create(dir.c_str(), report, this), nullptr);
	EXPECT_EQ(illumination_create("/nonexistent", report, this), nullptr);
	illumination_request(nullptr, TRUE);
	illumination_off(nullptr);
	illumination_free(nullptr);
}

TEST_F(Illumination, StartsDark) {
	create();
	EXPECT_EQ(value(), "0");
	EXPECT_TRUE(reports.empty());
}

TEST_F(Illumination, ReportsOnlyOnceSettled) {
	create();
	illumination_request(light, TRUE);
	EXPECT_EQ(value(), "1");
	spin(20);
	EXPECT_TRUE(reports.empty());
	spin(80);
	EXPECT_EQ(reports, std::vector<gboolean>({TRUE}));
	illumination_request(light, FALSE);
	EXPECT_EQ(value(), "0");
	EXPECT_EQ(reports, std::vector<gboolean>({TRUE, FALSE}));
}

TEST_F(Illumination, FingerLeavesBeforeSettled) {
	create();
	illumination_request(light, TRUE);
	illumination_request(light, FALSE);
	EXPECT_EQ(reports, std::vector<gboolean>({FALSE}));
	spin(20);
	EXPECT_EQ(value(), "1") << "not switched off while it is still being lit";
	spin(80);
	EXPECT_EQ(value(), "0");
	EXPECT_EQ(reports, std::vector<gboolean>({FALSE}));
}

TEST_F(Illumination, FingerBackBeforeSettled) {
	create();
	illumination_request(light, TRUE);
	spin(20);
	illumination_off(light);
	spin(10);
	illumination_request(light, TRUE);
	spin(35);
	EXPECT_TRUE(reports.empty()) << "settles again for the second touch";
	spin(65);
	EXPECT_EQ(value(), "1");
	EXPECT_EQ(reports, std::vector<gboolean>({TRUE}));
}

TEST_F(Illumination, OffIsSilent) {
	create();
	illumination_request(light, TRUE);
	illumination_off(light);
	spin(100);
	EXPECT_EQ(value(), "0");
	EXPECT_TRUE(reports.empty());
}

TEST_F(Illumination, FreeTurnsItOff) {
	create();
	illumination_request(light, TRUE);
	gint64 start = g_get_monotonic_time();
	illumination_free(light);
	light = nullptr;
	EXPECT_GE(g_get_monotonic_time() - start, 50000);
	EXPECT_EQ(value(), "0");
	spin(100);
	EXPECT_TRUE(reports.empty());
}

TEST_F(Illumination, FailureIsReported) {
	create();
	g_unlink(node().c_str());
	illumination_request(light, TRUE);
	EXPECT_EQ(reports, std::vector<gboolean>({FALSE}));
}
