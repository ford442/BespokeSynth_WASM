#pragma once

#include <cstdint>
#include <cstdlib>
#include <limits>
#include <mutex>
#include <unordered_map>

// Callback tokens are never reused, so an event queued after context destruction
// cannot dereference freed userdata or be attributed to a replacement context.
class GpuErrorCounter
{
public:
   GpuErrorCounter()
   {
      auto& state = registry();
      std::lock_guard<std::mutex> lock(state.mutex);
      if (state.nextToken == std::numeric_limits<uintptr_t>::max())
         std::abort();
      mToken = ++state.nextToken;
      state.counts.emplace(mToken, 0);
   }

   ~GpuErrorCounter()
   {
      auto& state = registry();
      std::lock_guard<std::mutex> lock(state.mutex);
      state.counts.erase(mToken);
   }

   GpuErrorCounter(const GpuErrorCounter&) = delete;
   GpuErrorCounter& operator=(const GpuErrorCounter&) = delete;

   uintptr_t token() const { return mToken; }

   uint32_t count() const
   {
      auto& state = registry();
      std::lock_guard<std::mutex> lock(state.mutex);
      return state.counts.at(mToken);
   }

   static void record(uintptr_t token)
   {
      auto& state = registry();
      std::lock_guard<std::mutex> lock(state.mutex);
      auto entry = state.counts.find(token);
      if (entry != state.counts.end() && entry->second != std::numeric_limits<uint32_t>::max())
         ++entry->second;
   }

private:
   struct Registry
   {
      std::mutex mutex;
      uintptr_t nextToken = 0;
      std::unordered_map<uintptr_t, uint32_t> counts;
   };

   static Registry& registry()
   {
      // The runtime's static owner can destroy a context during shutdown after
      // other statics; keep the callback registry alive for the process lifetime.
      static Registry* state = new Registry();
      return *state;
   }

   uintptr_t mToken = 0;
};
