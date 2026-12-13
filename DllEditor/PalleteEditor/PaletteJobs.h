#pragma once
#include <windows.h>
#include <future>
#include <optional>
#include <chrono>
#include <memory>
#include <stdexcept>

// No std::async destructor waits when a match or device goes away.
namespace PaletteJobs {
template<class Task> inline DWORD WINAPI RunFileTask(void* data) {
    std::unique_ptr<Task> task(static_cast<Task*>(data));
    (*task)();
    return 0;
}
template<class F> auto FileWork(F fn) {
    using Task=std::packaged_task<decltype(fn())()>;
    auto task=std::make_unique<Task>(std::move(fn));
    auto result=task->get_future();
    auto* work=task.release();
    if(!QueueUserWorkItem(RunFileTask<Task>,work,WT_EXECUTEDEFAULT)) {
        delete work;
        throw std::runtime_error("Could not schedule palette file operation.");
    }
    return result;
}

// Single consumer. A cold poll submits work and returns immediately. Failures
// are sticky so missing assets cannot trigger a fresh disk read on every draw.
template<class T> struct Resource {
    std::future<T> pending;
    std::optional<T> bytes;
    std::exception_ptr error;
    template<class F> const T* Poll(F load) {
        if(bytes)return &*bytes;
        if(error)std::rethrow_exception(error);
        if(!pending.valid()) {
            pending=PaletteJobs::FileWork(std::move(load));
            return nullptr;
        }
        if(pending.wait_for(std::chrono::seconds(0))!=std::future_status::ready)return nullptr;
        try {bytes.emplace(pending.get());}
        catch(...) {error=std::current_exception();throw;}
        return &*bytes;
    }
};
}
