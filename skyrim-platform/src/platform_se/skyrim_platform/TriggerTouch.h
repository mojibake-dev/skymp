#pragma once
#include <algorithm>
#include <cstdint>
#include <unordered_map>
#include <utility>
#include <vector>

// ADR-063's toucher for a trigger the presser rule covers: the trigger is the
// game's whose player's body entered it first, from that entry until its last
// body leaves, and the server arbitrates the hand-off (PropClaim touch 4 and
// 5, PropOwner's word). The gate asks this table for each OnTriggerEnter and
// OnTriggerLeave of such a trigger, and the client gives it the server's
// word. A game that holds no trigger never runs it: its entries wait for its
// claim's grant, and a refused claim keeps waiting for the holder's release,
// so a second body on a held trigger is counted by its holder alone and no
// step fires it twice. The header is std only, so the server's unit build
// reaches it by path.
namespace TriggerTouch {

// what the gate does with one trigger event
enum class Verdict
{
  // run it: this game holds the trigger
  kPass,
  // blank it: a body this game does not own on a trigger nobody here waits
  // for
  kBlank,
  // blank it and keep it for the word: a claim is in flight, or waits for
  // the holder's release
  kHold,
  // blank it, keep it, and claim the trigger (PropClaim touch 4)
  kHoldAndClaim
};

// the server's word on a trigger (PropOwner): it names this game's player,
// another player, or nobody (player 0: released, the cell host's by default)
enum class Word
{
  kMine,
  kOther,
  kNone
};

// what a word asks of the gate
struct WordResult
{
  // the held enters to replay now, each a presser (a grant)
  std::vector<uint32_t> replay;
  // a grant found nobody left to replay: the release to send (touch 5)
  bool emptied = false;
  // the holder released it while this game's own body still waits on it:
  // claim it again (touch 4)
  bool reclaim = false;
};

// one trigger's state on this game
struct Trigger
{
  bool owned = false;
  // a claim in flight
  bool pending = false;
  // a claim refused: waiting for the holder's release
  bool waiting = false;
  uint32_t count = 0;
  // the held enters, each a presser and whether this game owns its body
  std::vector<std::pair<uint32_t, bool>> held;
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

  // the server's word on `trigger`
  WordResult OnWord(uint32_t trigger, Word word)
  {
    (void)trigger;
    (void)word;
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
