// src/kagami/core/deep_stack.cpp

#include "core/deep_stack.h"

#include <cstddef>
#include <exception>
#include <utility>

#ifdef _WIN32
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>

#include <process.h>
#else
#include <pthread.h>
#endif

namespace kagami::core {

namespace {

constexpr std::size_t kMiB = std::size_t{1} << 20;
/// The first size tried; halved while the system refuses (ulimit -v, 32 bit).
/// libclang's parser takes about 7 KB for each nested cast, and a stack
/// overflow in it cannot be caught.
constexpr std::size_t kStackBytes = (sizeof(void*) >= 8 ? 1024 : 64) * kMiB;
constexpr std::size_t kLeastBytes = 16 * kMiB;

thread_local bool onDeep = false;

} // namespace

struct DeepThread::Impl {
  std::function<void()> task;
  std::exception_ptr thrown;
#ifdef _WIN32
  HANDLE handle = nullptr;
#else
  pthread_t handle{};
#endif
  bool running = false;

  void run() {
    onDeep = true;
    try {
      task();
    } catch (...) {
      thrown = std::current_exception();
    }
  }

#ifdef _WIN32
  static unsigned __stdcall entry(void* self) {
    static_cast<Impl*>(self)->run();
    return 0;
  }
  bool create(std::size_t bytes) {
    handle =
        reinterpret_cast<HANDLE>(_beginthreadex(nullptr, static_cast<unsigned>(bytes), &entry, this,
                                                STACK_SIZE_PARAM_IS_A_RESERVATION, nullptr));
    return handle != nullptr;
  }
  void wait() {
    WaitForSingleObject(handle, INFINITE);
    CloseHandle(handle);
  }
#else
  static void* entry(void* self) {
    static_cast<Impl*>(self)->run();
    return nullptr;
  }
  bool create(std::size_t bytes) {
    pthread_attr_t attributes;
    if (pthread_attr_init(&attributes) != 0)
      return false;
    const bool ok = pthread_attr_setstacksize(&attributes, bytes) == 0 &&
                    pthread_create(&handle, &attributes, &entry, this) == 0;
    pthread_attr_destroy(&attributes);
    return ok;
  }
  void wait() { pthread_join(handle, nullptr); }
#endif
};

DeepThread::DeepThread() = default;
DeepThread::DeepThread(DeepThread&&) noexcept = default;

DeepThread& DeepThread::operator=(DeepThread&& other) noexcept {
  if (this != &other) {
    if (impl_ && impl_->running)
      impl_->wait();
    impl_ = std::move(other.impl_);
  }
  return *this;
}

DeepThread::~DeepThread() {
  if (impl_ && impl_->running)
    impl_->wait();
}

bool DeepThread::start(std::function<void()> task) {
  auto impl = std::make_unique<Impl>();
  impl->task = std::move(task);
  for (std::size_t bytes = kStackBytes; bytes >= kLeastBytes; bytes /= 2) {
    if (impl->create(bytes)) {
      impl->running = true;
      impl_ = std::move(impl);
      return true;
    }
  }
  return false;
}

void DeepThread::join() {
  if (!impl_ || !impl_->running)
    return;
  impl_->wait();
  impl_->running = false;
  if (impl_->thrown)
    std::rethrow_exception(std::exchange(impl_->thrown, nullptr));
}

void onDeepStack(const std::function<void()>& task) {
  DeepThread thread;
  if (onDeep || !thread.start(task)) {
    task();
    return;
  }
  thread.join();
}

} // namespace kagami::core
