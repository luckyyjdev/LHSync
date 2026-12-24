#include <jni.h>

#include <string>

#include "pico_daemon.h"

namespace {

std::string FromJString(JNIEnv *env, jstring s) {
  if (!s) return "";
  const char *chars = env->GetStringUTFChars(s, nullptr);
  if (!chars) return "";
  std::string out(chars);
  env->ReleaseStringUTFChars(s, chars);
  return out;
}

}  // namespace

extern "C" {

JNIEXPORT jboolean JNICALL Java_io_github_lhsync_pico_NativeBridge_start(JNIEnv *env, jclass, jstring j_files_dir,
                                                                         jstring j_device_id) {
  std::string files_dir = FromJString(env, j_files_dir);
  std::string device_id = FromJString(env, j_device_id);
  return pico_lhsync::StartDaemon(files_dir, device_id) ? JNI_TRUE : JNI_FALSE;
}

JNIEXPORT void JNICALL Java_io_github_lhsync_pico_NativeBridge_requestStop(JNIEnv *, jclass) {
  pico_lhsync::RequestStopDaemon();
}

JNIEXPORT void JNICALL Java_io_github_lhsync_pico_NativeBridge_stop(JNIEnv *, jclass) {
  pico_lhsync::StopDaemon();
}

JNIEXPORT void JNICALL Java_io_github_lhsync_pico_NativeBridge_setTestCapture(JNIEnv *, jclass, jboolean enabled) {
  pico_lhsync::SetTestCapture(enabled == JNI_TRUE);
}

JNIEXPORT jstring JNICALL Java_io_github_lhsync_pico_NativeBridge_statusJson(JNIEnv *env, jclass) {
  std::string json = pico_lhsync::StatusJson();
  return env->NewStringUTF(json.c_str());
}

}  // extern "C"
