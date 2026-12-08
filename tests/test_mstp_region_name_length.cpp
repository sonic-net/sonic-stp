/*
 * Copyright 2026 Nexthop Systems Inc. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 *
 * The MST region name is a 32-octet field, so a name may be 32 characters
 * long. The bridge has to keep all of them.
 */

#include <cstring>
#include <string>

#include <gtest/gtest.h>

#include "fake_appdb.h"

#include "stpd_driver.h"

using stptest::FakeAppDb;

namespace {

std::string regionName()
{
    uint8_t octets[32];

    stptest_mstp_region_name_octets(octets);
    return std::string((const char *)octets, sizeof(octets));
}

std::string padded(const std::string &name)
{
    std::string out = name;

    out.resize(32, '\0');
    return out;
}

class MstpRegionNameLengthTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        stptest_init();
        stptest_reset_protocol();
        FakeAppDb::instance().reset();
        stptest_mstp_enable();
    }
};

TEST_F(MstpRegionNameLengthTest, A32CharacterNameIsKeptWhole)
{
    const std::string name = "abcdefghijklmnopqrstuvwxyz012345";
    ASSERT_EQ(name.size(), 32u);

    stptest_mstp_global_config_name(name.c_str());

    EXPECT_EQ(regionName(), name);
}

TEST_F(MstpRegionNameLengthTest, AShorterNameIsPaddedWithZeros)
{
    stptest_mstp_global_config_name("abcdefghijklmnopqrstuvwxyz012345");
    stptest_mstp_global_config_name("region1");

    EXPECT_EQ(regionName(), padded("region1"));
}

// Two names that differ only in the last character are two regions.
TEST_F(MstpRegionNameLengthTest, TheLastCharacterCounts)
{
    stptest_mstp_global_config_name("abcdefghijklmnopqrstuvwxyz012345");
    stptest_mstp_global_config_name("abcdefghijklmnopqrstuvwxyz012346");

    EXPECT_EQ(regionName(), "abcdefghijklmnopqrstuvwxyz012346");
}

}  // namespace
