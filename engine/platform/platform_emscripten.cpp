#if defined(__EMSCRIPTEN__)

#include <emscripten/emscripten.h>
#include <sys/stat.h>
#include <sys/types.h>

#include <cerrno>
#include <cstdio>

#include "engine/platform/platform.hpp"

namespace engine::platform {
namespace {

bool g_initialized = false;

EM_JS(void, js_idbfs_init, (), {
    if (typeof window === 'undefined') {
        return;
    }
    if (!window.__if_idbfs_state) {
        window.__if_idbfs_state = {
            mounted: false,
            ready: false,
            syncing: false,
            dirty: false,
            lastOk: true,
            lastError: "",
            loadCount: 0,
            syncCount: 0
        };
    }
    var st = window.__if_idbfs_state;
    if (st.mounted) {
        return;
    }
    try {
        try {
            FS.mkdir('/saves');
        } catch (mkErr) {
            if (!mkErr || mkErr.errno !== 20) {
                throw mkErr;
            }
        }
        FS.mount(IDBFS, {}, '/saves');
        st.mounted = true;
        st.syncing = true;
        FS.syncfs(true, function(err) {
            st.syncing = false;
            st.ready = true;
            st.loadCount += 1;
            if (err) {
                st.lastOk = false;
                st.lastError = String(err);
                console.error('[IronFront IDBFS] Error al cargar IndexedDB:', err);
            } else {
                st.lastOk = true;
                st.lastError = "";
                console.info('[IronFront IDBFS] /saves sincronizado desde IndexedDB.');
            }
            if (st.dirty) {
                st.dirty = false;
                window.__if_idbfs_flush();
            }
        });
    } catch (e) {
        st.mounted = false;
        st.ready = true;
        st.syncing = false;
        st.lastOk = false;
        st.lastError = String(e);
        console.error('[IronFront IDBFS] No se pudo montar IDBFS:', e);
    }

    window.__if_idbfs_flush = function() {
        var cur = window.__if_idbfs_state;
        if (!cur || !cur.mounted) {
            return;
        }
        if (cur.syncing) {
            cur.dirty = true;
            return;
        }
        cur.syncing = true;
        FS.syncfs(false, function(err) {
            cur.syncing = false;
            cur.syncCount += 1;
            if (err) {
                cur.lastOk = false;
                cur.lastError = String(err);
                console.error('[IronFront IDBFS] Error al persistir en IndexedDB:', err);
            } else {
                cur.lastOk = true;
                cur.lastError = "";
            }
            if (cur.dirty) {
                cur.dirty = false;
                window.__if_idbfs_flush();
            }
        });
    };
});

EM_JS(void, js_idbfs_sync, (), {
    if (typeof window !== 'undefined' && typeof window.__if_idbfs_flush === 'function') {
        window.__if_idbfs_flush();
    }
});

EM_JS(int, js_idbfs_is_ready, (), {
    return (typeof window !== 'undefined' && window.__if_idbfs_state && window.__if_idbfs_state.ready) ? 1 : 0;
});

EM_JS(int, js_idbfs_is_syncing, (), {
    return (typeof window !== 'undefined' && window.__if_idbfs_state && window.__if_idbfs_state.syncing) ? 1 : 0;
});

EM_JS(int, js_idbfs_last_ok, (), {
    if (typeof window === 'undefined' || !window.__if_idbfs_state) {
        return 1;
    }
    return window.__if_idbfs_state.lastOk ? 1 : 0;
});

} // namespace

bool initialize() noexcept {
    g_initialized = true;
    return true;
}

void shutdown() noexcept {
    g_initialized = false;
}

bool is_initialized() noexcept {
    return g_initialized;
}

std::uint64_t get_monotonic_time_ns() noexcept {
    const double ms = emscripten_get_now();
    if (ms <= 0.0) {
        return 0;
    }
    return static_cast<std::uint64_t>(ms * 1000000.0);
}

void sleep_milliseconds(std::uint32_t /*milliseconds*/) noexcept {
    // Blocking sleep is forbidden on the browser main thread.
}

void write_console(std::string_view text, bool is_error) noexcept {
    if (text.empty()) {
        return;
    }
    std::FILE* stream = is_error ? stderr : stdout;
    std::fwrite(text.data(), 1, text.size(), stream);
    std::fflush(stream);
}

std::size_t get_process_memory_bytes() noexcept {
    return 0;
}

const char* get_backend_name() noexcept {
    return "Emscripten (WebAssembly)";
}

bool ensure_directory_exists(const std::string& path) noexcept {
    if (path.empty()) {
        return false;
    }
    try {
        std::string current;
        current.reserve(path.size());
        for (std::size_t i = 0; i < path.size(); ++i) {
            const char ch = path[i];
            current.push_back(ch);
            if (ch == '/' && current.size() > 1U) {
                if (mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) {
                    return false;
                }
            }
        }
        if (mkdir(current.c_str(), 0755) != 0 && errno != EEXIST) {
            struct stat st = {};
            return (stat(current.c_str(), &st) == 0 && S_ISDIR(st.st_mode));
        }
        return true;
    } catch (...) {
        return false;
    }
}

std::string get_persistent_save_directory() noexcept {
    return "/saves";
}

std::string get_persistent_save_path(std::string_view filename) noexcept {
    try {
        std::string full = "/saves/";
        full.append(filename.data(), filename.size());
        return full;
    } catch (...) {
        return "/saves/iron_front_save.ifsav";
    }
}

void init_persistent_storage_async() noexcept {
    js_idbfs_init();
}

void sync_persistent_storage_async() noexcept {
    js_idbfs_sync();
}

bool is_persistent_storage_ready() noexcept {
    return js_idbfs_is_ready() != 0;
}

bool is_persistent_sync_in_flight() noexcept {
    return js_idbfs_is_syncing() != 0;
}

bool last_persistent_sync_ok() noexcept {
    return js_idbfs_last_ok() != 0;
}

const char* get_persistent_storage_backend_name() noexcept {
    return "Emscripten IDBFS (IndexedDB)";
}

} // namespace engine::platform

#endif // defined(__EMSCRIPTEN__)
