#include "TestUtils.hpp"

using Catch::Matchers::ContainsSubstring;

// A player's own name reaches every other game that streams it, whatever
// plugins the load order holds: no plugin's name hides it
TEST_CASE("A player's own name reaches the other game whatever the load order "
          "holds",
          "[PlayerName]")
{
  PartOne partOne;
  partOne.worldState.espmFiles.push_back("SweetPie.esp");
  partOne.GetActionListener();

  // Setup User 0 with "Oberyn"
  DoConnect(partOne, 0);
  partOne.CreateActor(0xff000ABC, { 1.f, 2.f, 3.f }, 180.f, 0x3c);
  partOne.SetUserActor(0, 0xff000ABC);
  const Appearance appearance = Appearance::FromJson(jAppearance["data"]);
  partOne.worldState.GetFormAt<MpActor>(0xff000ABC).SetAppearance(&appearance);

  // Clear previous messages (User 0 creation)
  partOne.Messages().clear();

  // Setup User 1
  DoConnect(partOne, 1);
  partOne.CreateActor(0xff000FFF, { 100.f, 200.f, 300.f }, 180.f, 0x3c);
  partOne.SetUserActor(1, 0xff000FFF);

  // User 1 should receive CreateActor for User 0 (Idx 0)
  auto res = FindRefrMessageIdx<CreateActorMessage>(partOne, 0);

  REQUIRE(res.filteredMessages.size() > 0);

  auto& msg = res.filteredMessages[0];
  REQUIRE(msg.appearance.has_value());
  // jAppearance's name
  REQUIRE(msg.appearance->name == "Oberyn");
}
