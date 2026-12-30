// src/kagami/core/deep_stack.h — threads for deeply nested code (T-99).
//
// Parsing (libclang included) and analysis recurse over the code they read, so
// a long expression or a long else-if chain needs far more stack than a thread
// has by default. What they need is reserved here; only what is used is
// committed.

#pragma once

#include <functional>
#include <memory>

namespace kagami::core {

/// A thread with a large reserved stack.
class DeepThread {
 public:
  DeepThread();
  DeepThread(DeepThread&&) noexcept;
  DeepThread& operator=(DeepThread&&) noexcept;
  ~DeepThread(); ///< joins

  /// false: no thread could be had, and `task` has not run. What `task`
  /// throws is kept for join().
  bool start(std::function<void()> task);
  /// Wait, and rethrow what the task threw.
  void join();

 private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

/// Run `task` on a deep stack and wait for it: on the calling thread when that
/// is one already, or when no other can be had.
void onDeepStack(const std::function<void()>& task);

} // namespace kagami::core
