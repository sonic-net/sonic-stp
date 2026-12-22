/*
 * Copyright 2026 Nexthop Systems Inc. All rights reserved.
 * SPDX-License-Identifier: Apache-2.0
 *
 * The transmit state machine of a port that is not enabled passes through
 * TRANSMIT_INIT to IDLE. Run while still in TRANSMIT_INIT, it logs an
 * unknown-state error on every link down.
 */

#include <gtest/gtest.h>

#include "fake_appdb.h"

#include "stpd_driver.h"

namespace {

const uint16_t kVlan = 100;
const uint16_t kMstId = 1;

class MstpPtxDisabledPortTest : public ::testing::Test
{
protected:
    void SetUp() override
    {
        stptest_init();
        stptest_reset_protocol();
        stptest::FakeAppDb::instance().reset();

        const uint16_t vlans[] = {kVlan};
        stptest_mstp_enable();
        stptest_mstp_global_config();
        for (uint32_t i = 0; i < STPTEST_NUM_PORTS; i++)
            stptest_mstp_port_config(stptest_port_name(i), 1);
        stptest_mstp_vlan_ports(kVlan, 1);
        stptest_mstp_add_instance(kMstId, vlans, 1);
        stptest_reset_error_log();
    }
};

// Long enough for protocol migration to finish checking and start sensing.
const unsigned int kMigrateTicks = 50;

TEST_F(MstpPtxDisabledPortTest, LinkFlapLogsNoUnknownState)
{
    const char *port = stptest_port_name(0);

    stptest_mstp_port_up(port);
    stptest_tick(kMigrateTicks);
    stptest_mstp_port_down(port);
    stptest_tick(10);
    stptest_mstp_port_up(port);
    stptest_tick(kMigrateTicks);

    EXPECT_EQ(stptest_error_log_count("unknown state"), 0u);
}

} // namespace
