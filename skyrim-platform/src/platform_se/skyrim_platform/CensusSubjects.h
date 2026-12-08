#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <sstream>
#include <string>
#include <string_view>

// the census's named subjects (ScriptNatives.cpp): fixed slots of nonzero
// keys, a slot 0 while free, claimed with no lock and no allocation, so the
// dispatch path asks them. The header is std only, so the server's T0 build
// reaches it by path
namespace CensusSubjects {

enum class Claim
{
  // the key took a free slot: its line is due
  kFirst,
  // the key holds a slot already
  kSeen,
  // every slot holds another key
  kFull
};

template <std::size_t N>
using Slots = std::array<std::atomic<std::uint64_t>, N>;

// a free slot claimed for the key, or the slot that holds it (a failed claim
// reads back who took it)
template <std::size_t N>
Claim ClaimKey(Slots<N>& slots, std::uint64_t key)
{
  for (auto& slot : slots) {
    std::uint64_t seen = slot.load(std::memory_order_relaxed);
    if (seen == 0 &&
        slot.compare_exchange_strong(seen, key, std::memory_order_relaxed)) {
      return Claim::kFirst;
    }
    if (seen == key) {
      return Claim::kSeen;
    }
  }
  return Claim::kFull;
}

// a not-hosted call's key: its native's row and its self, the row one up in
// the high word so no key is a free slot's 0
constexpr std::uint64_t RowSelfKey(std::size_t row, std::uint32_t selfId)
{
  return (static_cast<std::uint64_t>(row + 1) << 32) | selfId;
}

// the line naming a not-hosted call: its native, its self's form id, and the
// script and handler of the frame below the native's own (NameCaller), both
// empty when no script frame called it
inline std::string NotHostedLine(std::string_view cls, std::string_view fn,
                                 std::uint32_t selfId, std::string_view script,
                                 std::string_view handler)
{
  std::ostringstream line;
  line << "[verb:scripts] " << cls << '.' << fn << " on " << std::hex << selfId
       << ": run here on a self this seat does not own, called by ";
  if (script.empty() && handler.empty()) {
    line << "no script frame";
  } else {
    line << script << '.' << handler;
  }
  return line.str();
}

}
