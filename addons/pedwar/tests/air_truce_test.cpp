// 0.5.13-dev air truce: behaviour checks for the pure ambient law helicopter target rules.
#include "../src/air_truce.h"

#include <cstdio>
#include <limits>

static int g_pass = 0, g_fail = 0;
#define CHECK(x) do { if (x) ++g_pass; else { ++g_fail; std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #x); } } while (0)

int main() {
    using namespace airtruce;
    const float mn = kMinTargetAlt;
    const float mx = kMaxTargetAlt;

    CHECK(!looksAirborne(mn - 0.1f));
    CHECK(looksAirborne(mn));
    CHECK(looksAirborne(mn + 0.1f));
    CHECK(looksAirborne(85.0f));
    CHECK(looksAirborne(mx));
    CHECK(!looksAirborne(mx + 0.1f));
    CHECK(!looksAirborne(-1.0f));
    CHECK(!looksAirborne(0.0f));
    CHECK(!looksAirborne(std::numeric_limits<float>::quiet_NaN()));
    CHECK(!looksAirborne(std::numeric_limits<float>::infinity()));

    CHECK(ambientLawAircraft(true, true, true, 70.0f));
    CHECK(!ambientLawAircraft(false, true, true, 70.0f));  // not law
    CHECK(!ambientLawAircraft(true, false, true, 70.0f));  // on foot
    CHECK(!ambientLawAircraft(true, true, false, 70.0f));  // no vehicle handle
    CHECK(!ambientLawAircraft(true, true, true, 2.0f));    // car height
    CHECK(!ambientLawAircraft(true, true, true, -1.0f));   // height native unavailable

    CHECK(listedAirTarget(true, true, true));
    CHECK(!listedAirTarget(false, true, true));  // different handle
    CHECK(!listedAirTarget(true, false, true));  // ground ambient target
    CHECK(!listedAirTarget(true, true, false));  // no longer an enemy

    std::printf("air_truce_test: %d passed, %d failed\n", g_pass, g_fail);
    return g_fail ? 1 : 0;
}
