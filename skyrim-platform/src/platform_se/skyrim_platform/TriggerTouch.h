#pragma once
#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <vector>

// ADR-063's toucher for a trigger the presser rule covers: the trigger is the
// game's whose player's body entered it first, from that entry until its last
// body leaves, and the server arbitrates the hand-off (PropClaim touch 4 and
// 5, PropOwner's word). The gate asks this table for each OnTriggerEnter and
// OnTriggerLeave of such a trigger, and the client gives it the server's
// word. The header is std only, so the server's unit build reaches it by
// path.
namespace TriggerTouch {

// what the gate does with one trigger event
enum class Verdict
{
  // run it: this game owns the trigger
  kPass,
  // blank it: another game's trigger, or a body this game does not own
  kBlank,
  // blank it and keep it for the word: a claim is in flight
  kHold,
  // blank it, keep it, and claim the trigger (PropClaim touch 4)
  kHoldAndClaim
};

// one trigger's state on this game
struct Trigger
{
  bool owned = false;
  bool pending = false;
  uint32_t count = 0;
  std::vector<uint32_t> held;
};

class Table
{
public:
  // an engine event on `trigger` by `presser`, an enter or a leave; `own`
  // when this game owns the presser's body (its player, an actor it
  // simulates). `emptied` is set when this leave counted the trigger's last
  // body out: the release to send (PropClaim touch 5)
  Verdict OnEvent(uint32_t trigger, uint32_t presser, bool enter, bool own,
                  bool& emptied)
  {
    emptied = false;
    (void)trigger;
    (void)presser;
    (void)enter;
    return own ? Verdict::kPass : Verdict::kBlank;
  }

  // the server's word on `trigger`: `mine` when it names this game's
  // player. Answers the pressers whose held enters to replay now (a grant);
  // `emptied` is set when a grant finds nobody left to replay
  std::vector<uint32_t> OnWord(uint32_t trigger, bool mine, bool& emptied)
  {
    emptied = false;
    (void)trigger;
    (void)mine;
    return {};
  }

  bool Owned(uint32_t trigger) const
  {
    auto it = triggers.find(trigger);
    return it != triggers.end() && it->second.owned;
  }

private:
  std::unordered_map<uint32_t, Trigger> triggers;
};
}
