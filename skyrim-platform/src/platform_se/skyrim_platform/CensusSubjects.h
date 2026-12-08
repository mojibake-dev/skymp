#pragma once
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>

// the census's named subjects (ScriptNatives.cpp). The header is std only, so
// the server's T0 build reaches it by path
namespace CensusSubjects {

enum class Claim
{
  kFirst,
  kSeen,
  kFull
};

template <std::size_t N>
using Slots = std::array<std::atomic<std::uint64_t>, N>;

template <std::size_t N>
Claim ClaimKey(Slots<N>&, std::uint64_t)
{
  return Claim::kFull;
}

constexpr std::uint64_t RowSelfKey(std::size_t row, std::uint32_t selfId)
{
  return (static_cast<std::uint64_t>(row + 1) << 32) | selfId;
}

inline std::string NotHostedLine(std::string_view, std::string_view,
                                 std::uint32_t, std::string_view,
                                 std::string_view)
{
  return {};
}

}
