// SPDX-License-Identifier: MPL-2.0
#include "catch_amalgamated.hpp"

#include "OGSimNet/SimNetVersion.h"

#include <string>

static_assert(ogsimnet::kWireTokenFragment.view() == "ro1.ck2.pl1",
	"og-session-runtime task 21: og-sim-net's wire-token fragment is ro<roster>.ck<clock>.pl<local player> from its own three "
	"version constants (pl since og-brawler-bevy task 49). A version bump changes this string and the game's whole-token pin.");
static_assert(simWireToken::join({ simWireToken::kSimFragment, ogsimnet::kWireTokenFragment }).view() == "c15.r3.b3.e2.ro1.ck2.pl1"
		&& simWireToken::join({ simWireToken::kSimFragment, ogsimnet::kWireTokenFragment }).view().size() == 24u,
	"og-brawler-bevy task 49: og-simulation's fragment joined with og-sim-net's is the 24-character token a game pins, inside "
	"the token's 32 characters.");

TEST_CASE("SimNetVersion.TheWireTokenFragmentIsTheRosterClockAndLocalPlayerVersions", "[NetTransport][SimNetVersion]")
{
	CHECK(std::string(ogsimnet::kWireTokenFragment.view()) == "ro1.ck2.pl1");
	CHECK(std::string(simWireToken::join({ simWireToken::kSimFragment, ogsimnet::kWireTokenFragment }).view())
		== "c15.r3.b3.e2.ro1.ck2.pl1");
}
