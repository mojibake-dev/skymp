#include "ServerRefs.h"
#include <mutex>
#include <unordered_set>

namespace {
struct
{
  std::unordered_set<uint32_t> ids;
  std::mutex m;
} g_serverRefs;
}

bool ServerRefs::Is(uint32_t formId)
{
  std::lock_guard l(g_serverRefs.m);
  return g_serverRefs.ids.count(formId) != 0;
}

void ServerRefs::Set(uint32_t formId, bool known)
{
  std::lock_guard l(g_serverRefs.m);
  if (known) {
    g_serverRefs.ids.insert(formId);
  } else {
    g_serverRefs.ids.erase(formId);
  }
}

size_t ServerRefs::Count()
{
  std::lock_guard l(g_serverRefs.m);
  return g_serverRefs.ids.size();
}
