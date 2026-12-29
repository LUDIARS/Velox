// Domain: tests
// ThreadSanitizer のビルドにだけ入れる。配られている libc++ の本体は sanitizer 付きで作られて
// いないので、weak_ptr の数を減らす所の同期が ThreadSanitizer に見えず、規格どおりの使い方
// (2 つのスレッドで weak_ptr を写して捨てる) でも競合と報告される。見えない 1 つの関数だけを、
// 同じ手順で sanitizer 付きで作り直す。報告を抑えるのではないので、本当の競合は見つかる。
#include <memory>

_LIBCPP_BEGIN_NAMESPACE_STD
void __shared_weak_count::__release_weak() noexcept {
    // 数は「弱い参照の数 - 1」。0 なら自分が最後なので、減らさずに片付ける (libc++ と同じ)。
    if (__atomic_load_n(&__shared_weak_owners_, __ATOMIC_ACQUIRE) == 0)
        __on_zero_shared_weak();
    else if (__libcpp_atomic_refcount_decrement(__shared_weak_owners_) == -1)
        __on_zero_shared_weak();
}
_LIBCPP_END_NAMESPACE_STD
