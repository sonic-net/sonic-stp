/*
 * Copyright 2026 Nexthop Systems Inc. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 *
 * With no region name configured the bridge uses its base MAC as the name,
 * written in the same byte order as the MAC itself.
 */

#include <gtest/gtest.h>

#include "fake_appdb.h"

#include "stpd_driver.h"

namespace {

class MstpRegionNameTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        stptest_init();
        stptest_reset_protocol();
        stptest::FakeAppDb::instance().reset();
    }
};

// The driver's base MAC is 00:11:22:33:44:55.
TEST_F(MstpRegionNameTest, DefaultNameIsTheBaseMacInOrder)
{
    stptest_mstp_enable();

    EXPECT_STREQ(stptest_mstp_region_name(), "00-11-22-33-44-55");
}

// Deleting the region row brings the default name back.
TEST_F(MstpRegionNameTest, DefaultNameReturnsWhenTheRegionRowIsDeleted)
{
    stptest_mstp_enable();
    stptest_mstp_global_config();
    ASSERT_STREQ(stptest_mstp_region_name(), "test-region");
    stptest_mstp_global_delete();

    EXPECT_STREQ(stptest_mstp_region_name(), "00-11-22-33-44-55");
}

} // namespace
