// stub for the host tests (test/host): what amcmj1_gwlink, amcmj1_motdriver, amcmj1_cubedriver, dictionary.amcmj1 and the TETHER
// of embot/svc (tether_pcgateway) need. the same of amcmj1-svc-demo/test/host/stub
#pragma once
#include "embot_core.h"
namespace embot::os::rtos {
    struct mutex_t { int taken {0}; };
    inline mutex_t *mutex_new() { return new mutex_t; }
    inline bool mutex_take(mutex_t *m, embot::core::relTime) { if(nullptr == m) { return false; } m->taken++; return true; }
    inline void mutex_release(mutex_t *m) { if(nullptr != m) { m->taken--; } }
    inline void mutex_delete(mutex_t *m) { delete m; }
    class Lock
    {
    public:
        explicit Lock(mutex_t *m, embot::core::relTime tout = embot::core::reltimeWaitForever) : m_(m), taken_(mutex_take(m_, tout)) {}
        ~Lock() { if(taken_) { mutex_release(m_); } }
        Lock(const Lock &) = delete;
        Lock &operator=(const Lock &) = delete;
    private:
        mutex_t *m_ {nullptr};
        bool taken_ {false};
    };
    class LockIf
    {
    public:
        explicit LockIf(mutex_t *m, bool needed, embot::core::relTime tout = embot::core::reltimeWaitForever) : m_(m), taken_(needed && mutex_take(m_, tout)) {}
        ~LockIf() { if(taken_) { mutex_release(m_); } }
        LockIf(const LockIf &) = delete;
        LockIf &operator=(const LockIf &) = delete;
    private:
        mutex_t *m_ {nullptr};
        bool taken_ {false};
    };
}

// CriticalSection and Atomic of embot_os_rtos.h, as on a single-thread PC w/ atomic instructions
#include <atomic>
#include <type_traits>
namespace embot::os::rtos {
    class CriticalSection
    {
    public:
        explicit CriticalSection() = default;
        CriticalSection(const CriticalSection&) = delete;
        CriticalSection& operator=(const CriticalSection&) = delete;
    };

    template<typename T>
    class Atomic
    {
        static_assert(std::is_trivially_copyable_v<T> && (sizeof(T) <= 4), "Atomic holds a trivially copyable value of at most 4 bytes");
    public:
        constexpr explicit Atomic(T v) : value_(v) {}
        Atomic(const Atomic&) = delete;
        Atomic& operator=(const Atomic&) = delete;
        T load(std::memory_order order = std::memory_order_seq_cst) const { return value_.load(order); }
        void store(T v, std::memory_order order = std::memory_order_seq_cst) { value_.store(v, order); }
        T add(T v, std::memory_order order = std::memory_order_seq_cst) { return value_.fetch_add(v, order); }
        T exchange(T v, std::memory_order order = std::memory_order_seq_cst) { return value_.exchange(v, order); }
        bool compare_exchange(T &expected, T desired, std::memory_order order = std::memory_order_seq_cst) { return value_.compare_exchange_strong(expected, desired, order); }
    private:
        std::atomic<T> value_;
    };
}
