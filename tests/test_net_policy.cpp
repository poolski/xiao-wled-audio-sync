#include "check.h"
#include "net_policy.h"

static NetActions step(NetPolicy& p, uint32_t t, bool hasSsid, bool connected, int apClients = 0) {
  return p.update(NetInputs{t, hasSsid, connected, apClients});
}

static void test_no_ssid_opens_ap_and_never_connects() {
  NetPolicy p;
  NetActions a = step(p, 0, false, false);
  CHECK(a.apOn);
  CHECK(!a.connectNow);
  CHECK(p.state() == NetState::SetupAp);
  a = step(p, 100000, false, false);
  CHECK(a.apOn && !a.connectNow);
}

static void test_connects_at_start_without_ap() {
  NetPolicy p;
  NetActions a = step(p, 0, true, false);
  CHECK(a.connectNow);
  CHECK(!a.apOn);
  CHECK(p.state() == NetState::Connecting);
  a = step(p, 29999, true, false);
  CHECK(!a.connectNow && !a.apOn);
}

static void test_ap_after_30_s_without_connection() {
  NetPolicy p;
  step(p, 0, true, false);
  NetActions a = step(p, 30000, true, false);
  CHECK(a.apOn);
  CHECK(a.connectNow);  // retry at the same time
  CHECK(p.state() == NetState::SetupAp);
}

static void test_retries_every_30_s_while_ap_is_idle() {
  NetPolicy p;
  step(p, 0, true, false);
  step(p, 30000, true, false);
  CHECK(!step(p, 59999, true, false).connectNow);
  CHECK(step(p, 60000, true, false).connectNow);
}

static void test_no_retries_while_a_phone_uses_the_ap() {
  NetPolicy p;
  step(p, 0, true, false);
  step(p, 30000, true, false);
  CHECK(!step(p, 60000, true, false, 1).connectNow);
  CHECK(!step(p, 200000, true, false, 1).connectNow);
  CHECK(step(p, 200001, true, false, 0).connectNow);  // phone left, retry is overdue
}

static void test_connected_keeps_ap_for_60_s_then_stops_it() {
  NetPolicy p;
  step(p, 0, true, false);
  step(p, 30000, true, false);
  NetActions a = step(p, 40000, true, true);
  CHECK(p.state() == NetState::Connected);
  CHECK(a.apOn);
  CHECK(step(p, 99999, true, true).apOn);
  CHECK(!step(p, 100000, true, true).apOn);
}

static void test_connected_without_ap_never_opens_it() {
  NetPolicy p;
  step(p, 0, true, false);
  NetActions a = step(p, 5000, true, true);
  CHECK(!a.apOn && !a.connectNow);
  CHECK(!step(p, 500000, true, true).apOn);
}

static void test_lost_connection_opens_ap_after_30_s() {
  NetPolicy p;
  step(p, 0, true, false);
  step(p, 5000, true, true);
  NetActions a = step(p, 100000, true, false);
  CHECK(p.state() == NetState::Connecting);
  CHECK(!a.apOn);
  CHECK(!step(p, 129999, true, false).apOn);
  CHECK(step(p, 130000, true, false).apOn);
}

static void test_new_credentials_connect_now() {
  NetPolicy p;
  step(p, 0, true, false);
  step(p, 30000, true, false);
  p.credentials_changed();
  NetActions a = step(p, 31000, true, false, 1);  // even with a phone on the AP
  CHECK(a.connectNow);
  CHECK(a.apOn);
  CHECK(!step(p, 32000, true, false, 1).connectNow);
}

static void test_millis_wraparound() {
  NetPolicy p;
  step(p, 0xFFFFF000u, true, false);
  CHECK(!step(p, 0xFFFFFFFFu, true, false).apOn);
  CHECK(step(p, 0xFFFFF000u + 30000u, true, false).apOn);
}

TEST_MAIN(test_no_ssid_opens_ap_and_never_connects(); test_connects_at_start_without_ap();
          test_ap_after_30_s_without_connection(); test_retries_every_30_s_while_ap_is_idle();
          test_no_retries_while_a_phone_uses_the_ap(); test_connected_keeps_ap_for_60_s_then_stops_it();
          test_connected_without_ap_never_opens_it(); test_lost_connection_opens_ap_after_30_s();
          test_new_credentials_connect_now(); test_millis_wraparound();)
