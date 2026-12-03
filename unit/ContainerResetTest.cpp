#include "../skyrim-platform/src/platform_se/skyrim_platform/ContainerReset.h"
#include <catch2/catch_all.hpp>
#include <cstdint>

// The reset pass sends a reset event for every reference it resets (2514 in
// one pass of Bleak Falls Temple): the platform's sink
// passes on a container alone, and only on the game that owns it for the
// record, so the batch carries one call per reset container and none for the
// rest (filtered before anything crosses into JS).
TEST_CASE("A reset event is queued as the owner's Reset only for a reference "
          "whose base is a container",
          "[ContainerReset]")
{
  // FormType::NPC and FormType::Activator (FormTypes.h:183, :164)
  constexpr std::uint8_t kNpc = 0x2B;
  constexpr std::uint8_t kActivator = 0x18;
  REQUIRE(ContainerReset::Queues(ContainerReset::kContainerFormType, true));
  REQUIRE_FALSE(
    ContainerReset::Queues(ContainerReset::kContainerFormType, false));
  REQUIRE_FALSE(ContainerReset::Queues(kNpc, true));
  REQUIRE_FALSE(ContainerReset::Queues(kActivator, true));
}
