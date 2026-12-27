#include <jni.h>

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <thread>

#include "lyrics.hpp"

namespace {

std::atomic<bool> g_cancelled{false};
constexpr const char* kUserAgent = "LyricsDigger/1.0 (Android; C++ local lyrics scanner)";

std::string jbytes_to_string(JNIEnv* env, jbyteArray arr) {
    if (!arr) return {};
    jsize len = env->GetArrayLength(arr);
    if (len <= 0) return {};
    std::string out(static_cast<size_t>(len), '\0');
    env->GetByteArrayRegion(arr, 0, len, reinterpret_cast<jbyte*>(out.data()));
    return out;
}

jbyteArray string_to_jbytes(JNIEnv* env, const std::string& s) {
    jbyteArray arr = env->NewByteArray(static_cast<jsize>(s.size()));
    if (arr && !s.empty()) {
        env->SetByteArrayRegion(arr, 0, static_cast<jsize>(s.size()),
                                reinterpret_cast<const jbyte*>(s.data()));
    }
    return arr;
}

void interruptible_sleep(int ms) {
    int remaining = ms;
    while (remaining > 0 && !g_cancelled.load()) {
        int step = remaining > 25 ? 25 : remaining;
        std::this_thread::sleep_for(std::chrono::milliseconds(step));
        remaining -= step;
    }
}

} // namespace

extern "C" JNIEXPORT void JNICALL
Java_com_lyricsdigger_app_MainActivity_nativeCancel(JNIEnv*, jclass) {
    g_cancelled.store(true);
}

extern "C" JNIEXPORT jintArray JNICALL
Java_com_lyricsdigger_app_MainActivity_nativeScanFolder(
    JNIEnv* env,
    jobject thiz,
    jbyteArray folder_bytes
) {
    g_cancelled.store(false);
    std::string folder = jbytes_to_string(env, folder_bytes);

    jclass cls = env->GetObjectClass(thiz);
    jmethodID http_mid = env->GetMethodID(cls, "httpGetBytes", "([B[B)[B");
    jmethodID prog_mid = env->GetMethodID(cls, "onNativeProgress", "(IIIII[B)V");
    jbyteArray ua_bytes = string_to_jbytes(env, kUserAgent);

    auto http_get = [&](const std::string& url) -> ld::HttpResponse {
        ld::HttpResponse resp;
        if (!http_mid || g_cancelled.load()) return resp;
        jbyteArray url_bytes = string_to_jbytes(env, url);
        auto res = static_cast<jbyteArray>(env->CallObjectMethod(thiz, http_mid, url_bytes, ua_bytes));
        env->DeleteLocalRef(url_bytes);
        if (env->ExceptionCheck()) {
            env->ExceptionClear();
            return resp;
        }
        if (!res) return resp;
        jsize n = env->GetArrayLength(res);
        if (n >= 4) {
            uint8_t hdr[4] = {};
            env->GetByteArrayRegion(res, 0, 4, reinterpret_cast<jbyte*>(hdr));
            resp.status = (static_cast<int>(hdr[0]) << 24) |
                          (static_cast<int>(hdr[1]) << 16) |
                          (static_cast<int>(hdr[2]) << 8) |
                          static_cast<int>(hdr[3]);
            if (n > 4) {
                resp.body.resize(static_cast<size_t>(n - 4));
                env->GetByteArrayRegion(res, 4, n - 4, reinterpret_cast<jbyte*>(resp.body.data()));
            }
        }
        env->DeleteLocalRef(res);
        return resp;
    };

    auto on_progress = [&](int done, int total, int saved, int skipped, int missed, const std::string& msg) {
        if (!prog_mid) return;
        jbyteArray msg_bytes = string_to_jbytes(env, msg);
        env->CallVoidMethod(thiz, prog_mid, done, total, saved, skipped, missed, msg_bytes);
        env->DeleteLocalRef(msg_bytes);
        if (env->ExceptionCheck()) env->ExceptionClear();
    };

    ld::ScanSummary sum = ld::process_folder(folder, http_get, g_cancelled, interruptible_sleep, on_progress);

    if (ua_bytes) env->DeleteLocalRef(ua_bytes);
    env->DeleteLocalRef(cls);

    jint vals[6] = {sum.total, sum.saved, sum.skipped, sum.missed, sum.errors, sum.cancelled ? 1 : 0};
    jintArray out = env->NewIntArray(6);
    if (out) env->SetIntArrayRegion(out, 0, 6, vals);
    return out;
}
